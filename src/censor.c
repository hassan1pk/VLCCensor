/*****************************************************************************
 * censor.c : VLC 3.x plugin that censors video (blur/blackout) and audio
 *            (mute) over time ranges described by an SRT-style .censor file.
 *
 * The plugin bundles three cooperating modules in one DLL:
 *   - "censor_video"   (video filter)  : pixelate or blackout frames
 *   - "censor_audio"   (audio filter)  : mute samples
 *   - "censor_control" (interface)     : find/parse the .censor file for the
 *                                        currently playing media and publish
 *                                        the schedule to the two filters.
 *
 * They communicate through a single process-global state guarded by a mutex
 * (safe because all three live in the same DLL).
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <vlc_common.h>
#include <vlc_variables.h>
#include <vlc_subpicture.h>

/* vlc_fixups.h (which defines the gettext shims) is not pulled in for
 * out-of-tree builds; we don't translate, so make N_()/_() identities. */
#ifndef N_
# define N_(str) (str)
#endif
#ifndef _
# define _(str)  (str)
#endif

#include <vlc_plugin.h>
#include <vlc_filter.h>
#include <vlc_picture.h>
#include <vlc_block.h>
#include <vlc_aout.h>
#include <vlc_fourcc.h>
#include <vlc_actions.h>
#include <vlc_interface.h>
#include <vlc_playlist.h>
#include <vlc_input.h>
#include <vlc_url.h>
#include <vlc_fs.h>
#include <vlc_threads.h>

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "censor_parse.h"

/*****************************************************************************
 * Shared state
 *****************************************************************************/
/*
 * Timing model: a video filter never sees the media's stream timestamp -
 * picture->date is the display deadline in the mdate() clock. So instead of
 * matching per-frame timestamps, the control interface polls the input's true
 * playback position (the "time" variable), evaluates the schedule, and
 * publishes the currently-active flags here. The filters simply apply them.
 * current_flags is atomic so the filters read it lock-free on every frame.
 */
typedef struct
{
    vlc_mutex_t       lock;             /* protects sched/key/tuning */
    bool              enabled;          /* master on/off */
    int64_t           guard_us;         /* edge padding (censor-biased) */
    int64_t           offset_us;        /* timeline nudge */
    censor_schedule_t sched;            /* current windows */
    char             *key;              /* identity of what is loaded */
    _Atomic unsigned  current_flags;    /* published by control, read by filters */
    _Atomic int       toggle;           /* hotkey override: -1 follow config,
                                           0 forced off, 1 forced on */
    _Atomic bool      hw_active;        /* true when video filter sees HW frames */
} censor_state_t;

static censor_state_t g_state =
{
    .lock          = VLC_STATIC_MUTEX,
    .enabled       = true,
    .guard_us      = 250000,   /* 250 ms default guard (censor-biased) */
    .offset_us     = 0,
    .sched         = { NULL, 0 },
    .key           = NULL,
    .current_flags = 0,
    .toggle        = -1,
    .hw_active     = false,
};

/* Resolve whether censoring is currently enabled: a hotkey override wins over
 * the configured default. */
static bool censor_enabled(intf_thread_t *p_intf)
{
    int tog = atomic_load(&g_state.toggle);
    if (tog >= 0)
        return tog != 0;
    return var_InheritBool(p_intf, "censor-enabled");
}

static inline unsigned censor_now(void)
{
    return atomic_load(&g_state.current_flags);
}

/*****************************************************************************
 * Video filter : pixelate (VBL) / blackout (VBO)
 *****************************************************************************/
static void blackout_picture(picture_t *pic)
{
    const vlc_fourcc_t chroma = pic->format.i_chroma;
    const bool is_yuv = vlc_fourcc_IsYUV(chroma);

    for (int i = 0; i < pic->i_planes; i++)
    {
        plane_t *p = &pic->p[i];
        uint8_t  fill;

        if (is_yuv && pic->i_planes >= 2)
            fill = (i == 0) ? 16 : 128;   /* luma black / neutral chroma */
        else
            fill = 0;                     /* RGB / packed: zero is black */

        memset(p->p_pixels, fill, (size_t)p->i_pitch * p->i_lines);
    }
}

/* Block-average pixelation. Respects bytes-per-pixel so packed formats keep
 * their channels separate; planar YUV planes are 1 byte/sample. */
static void pixelate_picture(picture_t *pic)
{
    const vlc_fourcc_t chroma = pic->format.i_chroma;
    const vlc_chroma_description_t *desc =
        vlc_fourcc_GetChromaDescription(chroma);

    /* bytes per pixel only matters for single-plane packed formats */
    int bpp = 1;
    if (desc && desc->plane_count == 1 && desc->pixel_size > 0)
        bpp = (int)desc->pixel_size;

    const int NB = 24;   /* ~24 blocks across the frame -> chunky mosaic */

    for (int i = 0; i < pic->i_planes; i++)
    {
        plane_t *p = &pic->p[i];
        const int px_per_line = p->i_visible_pitch / bpp;
        if (px_per_line <= 0 || p->i_visible_lines <= 0)
            continue;

        int bw = px_per_line / NB;       if (bw < 2) bw = 2;
        int bh = p->i_visible_lines / NB; if (bh < 2) bh = 2;

        for (int by = 0; by < p->i_visible_lines; by += bh)
        {
            int yh = (by + bh <= p->i_visible_lines) ? bh
                                                     : p->i_visible_lines - by;
            for (int bx = 0; bx < px_per_line; bx += bw)
            {
                int xw = (bx + bw <= px_per_line) ? bw : px_per_line - bx;

                for (int c = 0; c < bpp; c++)
                {
                    /* average this channel over the block */
                    unsigned sum = 0, cnt = 0;
                    for (int y = 0; y < yh; y++)
                    {
                        uint8_t *row = p->p_pixels
                                     + (size_t)(by + y) * p->i_pitch
                                     + (size_t)bx * bpp + c;
                        for (int x = 0; x < xw; x++)
                        {
                            sum += row[(size_t)x * bpp];
                            cnt++;
                        }
                    }
                    uint8_t avg = cnt ? (uint8_t)(sum / cnt) : 0;
                    for (int y = 0; y < yh; y++)
                    {
                        uint8_t *row = p->p_pixels
                                     + (size_t)(by + y) * p->i_pitch
                                     + (size_t)bx * bpp + c;
                        for (int x = 0; x < xw; x++)
                            row[(size_t)x * bpp] = avg;
                    }
                }
            }
        }
    }
}

static picture_t *VideoFilter(filter_t *p_filter, picture_t *p_pic)
{
    VLC_UNUSED(p_filter);
    unsigned flags = censor_now();

    /* HW-decoded frames have no CPU pixels (null pointer or zero planes).
     * The overlay sub source handles VBO and VBL fallback in that case. */
    bool hw = (p_pic->i_planes < 1 || p_pic->p[0].p_pixels == NULL);
    atomic_store(&g_state.hw_active, hw);

    if (!hw)
    {
        if (flags & CENSOR_FLAG_VBO)
            blackout_picture(p_pic);
        else if (flags & CENSOR_FLAG_VBL)
            pixelate_picture(p_pic);
    }

    return p_pic;   /* modified in place (or untouched) */
}

static int OpenVideo(vlc_object_t *obj)
{
    filter_t *p_filter = (filter_t *)obj;
    /* identity format negotiation; we edit pixels in place */
    p_filter->fmt_out.video = p_filter->fmt_in.video;
    p_filter->pf_video_filter = VideoFilter;
    msg_Info(p_filter, "censor video filter active");
    return VLC_SUCCESS;
}

static void CloseVideo(vlc_object_t *obj)
{
    VLC_UNUSED(obj);
}

/*****************************************************************************
 * Audio filter : mute (AM)
 *****************************************************************************/
static block_t *AudioFilter(filter_t *p_filter, block_t *p_block)
{
    VLC_UNUSED(p_filter);
    if (p_block == NULL)
        return NULL;

    unsigned flags = censor_now();
    if (flags & CENSOR_FLAG_AM)
        memset(p_block->p_buffer, 0, p_block->i_buffer);  /* PCM silence */

    return p_block;
}

static int OpenAudio(vlc_object_t *obj)
{
    filter_t *p_filter = (filter_t *)obj;

    /* Only insert into linear PCM chains; never touch passthrough/SPDIF. */
    if (!AOUT_FMT_LINEAR(&p_filter->fmt_in.audio))
        return VLC_EGENERIC;

    p_filter->fmt_out.audio = p_filter->fmt_in.audio;
    p_filter->pf_audio_filter = AudioFilter;
    msg_Info(p_filter, "censor audio filter active");
    return VLC_SUCCESS;
}

static void CloseAudio(vlc_object_t *obj)
{
    VLC_UNUSED(obj);
}

/*****************************************************************************
 * Interface control : locate + parse the .censor file, publish schedule
 *****************************************************************************/
struct intf_sys_t
{
    vlc_thread_t    thread;
    atomic_bool     alive;
    uint_fast32_t   hotkey;        /* keycode that toggles censoring, 0 = none */
    vlc_object_t   *libvlc;        /* where the "key-pressed" var lives */
    bool            key_registered;
};

/* Read an entire file (UTF-8 path aware) into a malloc'd, NUL-terminated
 * buffer. Returns NULL on failure; *out_len excludes the terminator. */
static char *read_whole_file(const char *path, size_t *out_len)
{
    FILE *f = vlc_fopen(path, "rb");
    if (!f) return NULL;

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    rewind(f);

    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }

    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = '\0';
    if (out_len) *out_len = got;
    return buf;
}

/* Given a local filesystem path to the media, return a malloc'd sibling path
 * with the extension replaced by ".censor". */
static char *derive_censor_path(const char *media_path)
{
    size_t len = strlen(media_path);
    /* find last path separator */
    size_t sep = 0; int have_sep = 0;
    for (size_t i = 0; i < len; i++)
        if (media_path[i] == '/' || media_path[i] == '\\') { sep = i; have_sep = 1; }

    /* find last '.' after the separator */
    size_t dot = len; int have_dot = 0;
    for (size_t i = (have_sep ? sep + 1 : 0); i < len; i++)
        if (media_path[i] == '.') { dot = i; have_dot = 1; }

    size_t base = have_dot ? dot : len;
    char *out = malloc(base + sizeof(".censor"));
    if (!out) return NULL;
    memcpy(out, media_path, base);
    memcpy(out + base, ".censor", sizeof(".censor"));
    return out;
}

/* Resolve the censor file to use for the current media + config. Returns a
 * malloc'd local path, or NULL if none can be determined. `manual` is the
 * configured override (may be NULL/empty); `media_uri` is the playing item. */
static char *resolve_censor_path(const char *manual, const char *media_uri)
{
    if (manual && *manual)
    {
        if (strstr(manual, "://"))           /* a URI was given */
        {
            char *p = vlc_uri2path(manual);
            if (p) return p;
        }
        return strdup(manual);               /* plain filesystem path */
    }

    if (media_uri && *media_uri)
    {
        char *local = vlc_uri2path(media_uri);
        if (local)
        {
            char *c = derive_censor_path(local);
            free(local);
            return c;
        }
    }
    return NULL;
}

/* Replace the published schedule under lock. Takes ownership of new_sched. */
static void publish_schedule(bool enabled, censor_schedule_t *new_sched,
                             char *new_key)
{
    vlc_mutex_lock(&g_state.lock);
    g_state.enabled = enabled;
    censor_schedule_clear(&g_state.sched);
    if (new_sched) g_state.sched = *new_sched;
    free(g_state.key);
    g_state.key = new_key;
    vlc_mutex_unlock(&g_state.lock);
}

static void *RunControl(void *data)
{
    intf_thread_t *p_intf = data;
    intf_sys_t    *sys    = p_intf->p_sys;
    playlist_t    *pl     = pl_Get(p_intf);

    while (atomic_load(&sys->alive))
    {
        bool  enabled  = censor_enabled(p_intf);
        char *manual   = var_InheritString(p_intf, "censor-file");

        /* publish tuning each tick so prefs changes take effect live */
        vlc_mutex_lock(&g_state.lock);
        g_state.guard_us  = var_InheritInteger(p_intf, "censor-guard-ms") * 1000;
        g_state.offset_us = var_InheritInteger(p_intf, "censor-offset-ms") * 1000;
        g_state.enabled   = enabled;
        vlc_mutex_unlock(&g_state.lock);

        /* current media URI + playback position */
        char *media_uri = NULL;
        int64_t play_time = VLC_TICK_INVALID;
        bool have_input = false;
        input_thread_t *in = playlist_CurrentInput(pl);
        if (in)
        {
            have_input = true;
            input_item_t *item = input_GetItem(in);
            if (item) media_uri = input_item_GetURI(item);
            play_time = var_GetInteger(in, "time");
            vlc_object_release(in);
        }

        char *path = enabled ? resolve_censor_path(manual, media_uri) : NULL;

        /* build an identity key to detect changes cheaply */
        char key[1024];
        snprintf(key, sizeof(key), "%d|%s", enabled ? 1 : 0,
                 path ? path : "");

        int changed;
        vlc_mutex_lock(&g_state.lock);
        changed = (g_state.key == NULL) || strcmp(g_state.key, key) != 0;
        vlc_mutex_unlock(&g_state.lock);

        if (changed)
        {
            censor_schedule_t sched = { NULL, 0 };
            int errors = 0;
            if (path)
            {
                size_t len = 0;
                char *buf = read_whole_file(path, &len);
                if (buf)
                {
                    const char *p = buf; size_t plen = len;
                    if (len >= 3 && (unsigned char)buf[0] == 0xEF &&
                        (unsigned char)buf[1] == 0xBB &&
                        (unsigned char)buf[2] == 0xBF) { p += 3; plen -= 3; }
                    censor_parse_buffer(p, plen, &sched, &errors);
                    free(buf);
                    msg_Info(p_intf, "censor: loaded %u window(s) from %s "
                             "(%d malformed skipped)",
                             (unsigned)sched.count, path, errors);
                }
                else
                    msg_Dbg(p_intf, "censor: no file at %s", path);
            }
            else if (enabled)
                msg_Dbg(p_intf, "censor: no censor file for current media");

            publish_schedule(enabled, &sched, strdup(key));
        }

        /* evaluate the schedule at the current playback position and publish
         * the active flags for the filters to apply */
        unsigned flags = 0;
        if (enabled && have_input && play_time != VLC_TICK_INVALID)
        {
            vlc_mutex_lock(&g_state.lock);
            flags = censor_flags_at(&g_state.sched,
                                    play_time - g_state.offset_us,
                                    g_state.guard_us);
            vlc_mutex_unlock(&g_state.lock);
        }
        atomic_store(&g_state.current_flags, flags);

        free(path);
        free(manual);
        free(media_uri);

        msleep(40000);   /* 40 ms poll: <=40 ms latency, guard keeps it safe */
    }
    return NULL;
}

/* Fires on every key press while VLC has focus; toggles censoring when our
 * configured key is seen. */
static int KeyCallback(vlc_object_t *obj, const char *var,
                       vlc_value_t old, vlc_value_t newval, void *data)
{
    VLC_UNUSED(obj); VLC_UNUSED(var); VLC_UNUSED(old);
    intf_thread_t *p_intf = data;
    intf_sys_t    *sys    = p_intf->p_sys;

    if ((uint_fast32_t)newval.i_int != sys->hotkey)
        return VLC_SUCCESS;

    bool now_on = censor_enabled(p_intf);
    atomic_store(&g_state.toggle, now_on ? 0 : 1);   /* flip */
    if (now_on)
        atomic_store(&g_state.current_flags, 0);     /* clear immediately */
    msg_Info(p_intf, "censor: toggled %s (hotkey)", now_on ? "OFF" : "ON");
    return VLC_SUCCESS;
}

static int OpenControl(vlc_object_t *obj)
{
    intf_thread_t *p_intf = (intf_thread_t *)obj;

    intf_sys_t *sys = calloc(1, sizeof(*sys));
    if (!sys) return VLC_ENOMEM;
    p_intf->p_sys = sys;
    atomic_init(&sys->alive, true);

    /* register the toggle hotkey (if configured) on the libvlc "key-pressed" */
    char *keystr = var_InheritString(p_intf, "censor-hotkey");
    if (keystr && *keystr)
        sys->hotkey = vlc_str2keycode(keystr);
    free(keystr);
    if (sys->hotkey != 0 && sys->hotkey != KEY_UNSET)
    {
        sys->libvlc = VLC_OBJECT(p_intf->obj.libvlc);
        var_Create(sys->libvlc, "key-pressed", VLC_VAR_INTEGER);
        var_AddCallback(sys->libvlc, "key-pressed", KeyCallback, p_intf);
        sys->key_registered = true;
    }

    if (vlc_clone(&sys->thread, RunControl, p_intf, VLC_THREAD_PRIORITY_LOW))
    {
        if (sys->key_registered)
        {
            var_DelCallback(sys->libvlc, "key-pressed", KeyCallback, p_intf);
            var_Destroy(sys->libvlc, "key-pressed");
        }
        free(sys);
        p_intf->p_sys = NULL;
        return VLC_EGENERIC;
    }
    msg_Info(p_intf, "censor control interface started%s",
             sys->key_registered ? " (toggle hotkey active)" : "");
    return VLC_SUCCESS;
}

static void CloseControl(vlc_object_t *obj)
{
    intf_thread_t *p_intf = (intf_thread_t *)obj;
    intf_sys_t    *sys    = p_intf->p_sys;

    atomic_store(&sys->alive, false);
    vlc_join(sys->thread, NULL);

    if (sys->key_registered)
    {
        var_DelCallback(sys->libvlc, "key-pressed", KeyCallback, p_intf);
        var_Destroy(sys->libvlc, "key-pressed");
    }
    free(sys);

    /* drop the published schedule so leftover state can't censor */
    atomic_store(&g_state.current_flags, 0);
    publish_schedule(true, NULL, NULL);
}

/*****************************************************************************
 * Overlay sub source : full-frame black subpicture composited over the video.
 *
 * Fires when VBO is active (always), or when VBL is active but HW decoding
 * prevents the video filter from touching pixels (VBL falls back to blackout).
 * Because subpictures are composited by VLC's display layer after HW decode,
 * this works regardless of avcodec-hw setting.
 *****************************************************************************/
typedef struct
{
    picture_t *p_black;   /* cached solid-black YUVA frame, NULL until first use */
    int        i_width;
    int        i_height;
} overlay_sys_t;

static subpicture_t *OverlayGet(filter_t *p_filter, mtime_t date)
{
    overlay_sys_t *p_sys  = (overlay_sys_t *)p_filter->p_sys;
    unsigned       flags  = censor_now();

    bool want = (flags & CENSOR_FLAG_VBO) ||
                ((flags & CENSOR_FLAG_VBL) && atomic_load(&g_state.hw_active));
    if (!want)
        return NULL;

    /* Determine video height from fmt (prefer fmt_out, fall back to fmt_in). */
    const video_format_t *vfmt = (p_filter->fmt_out.video.i_visible_height > 0)
                                 ? &p_filter->fmt_out.video
                                 : &p_filter->fmt_in.video;

    unsigned vis_h = vfmt->i_visible_height ? vfmt->i_visible_height : vfmt->i_height;
    if (!vis_h) vis_h = 1080;
    int h = (int)vis_h;

    /* Picture width: use a fixed 3840 regardless of the video's coded width.
     *
     * VLC's sub-source compositor may render the region picture at its native
     * pixel dimensions without stretching it to fill the coordinate space.
     * When the output surface (display window, HW back-buffer) is wider than
     * the video's coded width — e.g. an ultrawide monitor, a HW decoder that
     * pads to a 2048-pixel stride, or a window wider than the video DAR —
     * a picture sized to the video width leaves the right edge uncovered.
     *
     * 3840 px covers HD (1920), QHD (2560), ultrawide HD (3440), and 4K (3840).
     * i_original_picture_width is set to the same value so the coordinate space
     * is consistent with the picture; VLC scales i_x/i_y by display/3840 and
     * the picture either scales with it (if the compositor does stretch) or
     * clips at the display edge (if it renders native) — both give full coverage
     * for any display up to 3840 px wide. */
    const int pic_w = 3840;

    /* (re)allocate the cached black picture if dimensions changed */
    if (!p_sys->p_black || p_sys->i_width != pic_w || p_sys->i_height != h)
    {
        if (p_sys->p_black) { picture_Release(p_sys->p_black); p_sys->p_black = NULL; }

        video_format_t fmt;
        video_format_Init(&fmt, VLC_CODEC_YUVA);
        fmt.i_width = fmt.i_visible_width  = (unsigned)pic_w;
        fmt.i_height = fmt.i_visible_height = (unsigned)h;
        fmt.i_sar_num = fmt.i_sar_den = 1;

        p_sys->p_black = picture_NewFromFormat(&fmt);
        if (p_sys->p_black)
        {
            /* Y=16 (black), U/V=128 (neutral chroma), A=255 (fully opaque) */
            const uint8_t fill[4] = { 16, 128, 128, 255 };
            for (int i = 0; i < 4; i++)
                memset(p_sys->p_black->p[i].p_pixels, fill[i],
                       (size_t)p_sys->p_black->p[i].i_pitch *
                       p_sys->p_black->p[i].i_lines);
        }
        p_sys->i_width  = pic_w;
        p_sys->i_height = h;
    }

    if (!p_sys->p_black)
        return NULL;

    subpicture_t *p_sub = filter_NewSubpicture(p_filter);
    if (!p_sub) return NULL;

    p_sub->i_start    = date;
    p_sub->i_stop     = date + 80000;   /* 80 ms > poll interval, avoids flicker */
    p_sub->b_ephemer = true;
    p_sub->i_original_picture_width  = pic_w;
    p_sub->i_original_picture_height = h;

    subpicture_region_t *p_region = subpicture_region_New(&p_sys->p_black->format);
    if (!p_region) { subpicture_Delete(p_sub); return NULL; }

    /* replace the region's auto-allocated picture with a held ref to our cache */
    picture_Release(p_region->p_picture);
    p_region->p_picture = picture_Hold(p_sys->p_black);

    p_region->i_x     = 0;
    p_region->i_y     = 0;
    p_region->i_align = SUBPICTURE_ALIGN_TOP | SUBPICTURE_ALIGN_LEFT;

    p_sub->p_region = p_region;
    return p_sub;
}

static int OpenOverlay(vlc_object_t *obj)
{
    filter_t      *p_filter = (filter_t *)obj;
    overlay_sys_t *p_sys    = calloc(1, sizeof(*p_sys));
    if (!p_sys) return VLC_ENOMEM;

    p_filter->p_sys        = (filter_sys_t *)p_sys;
    p_filter->pf_sub_source = OverlayGet;
    msg_Info(p_filter, "censor overlay active");
    return VLC_SUCCESS;
}

static void CloseOverlay(vlc_object_t *obj)
{
    filter_t      *p_filter = (filter_t *)obj;
    overlay_sys_t *p_sys    = (overlay_sys_t *)p_filter->p_sys;
    if (p_sys->p_black) picture_Release(p_sys->p_black);
    free(p_sys);
}

/*****************************************************************************
 * Module descriptor
 *****************************************************************************/
#define ENABLED_TEXT  N_("Enable censoring")
#define ENABLED_LONG  N_("Master switch for the censor plugin. When off, " \
                         "video and audio pass through untouched.")
#define FILE_TEXT     N_("Censor file")
#define FILE_LONG     N_("Path to a .censor file to use. If empty, a file " \
                         "with the same name as the media (but .censor " \
                         "extension) is loaded automatically when present.")
#define GUARD_TEXT    N_("Edge guard (ms)")
#define GUARD_LONG    N_("Expand every censor window by this many " \
                         "milliseconds on each side so nothing leaks at " \
                         "boundaries.")
#define OFFSET_TEXT   N_("Timeline offset (ms)")
#define OFFSET_LONG   N_("Shift all censor windows by this many milliseconds " \
                         "(positive = later). Use to compensate for media " \
                         "whose timestamps do not start at zero.")
#define HOTKEY_TEXT   N_("Toggle hotkey")
#define HOTKEY_LONG   N_("Key that turns censoring on/off during playback " \
                         "(overrides the master switch until VLC restarts).")

vlc_module_begin()
    set_shortname("Censor")
    set_description(N_("Time-based video/audio censor"))
    set_category(CAT_VIDEO)
    set_subcategory(SUBCAT_VIDEO_VFILTER)
    set_capability("video filter", 0)
    set_callbacks(OpenVideo, CloseVideo)
    add_shortcut("censor_video")

    add_bool("censor-enabled", true, ENABLED_TEXT, ENABLED_LONG, false)
    add_loadfile("censor-file", NULL, FILE_TEXT, FILE_LONG, false)
    add_integer_with_range("censor-guard-ms", 250, 0, 5000,
                           GUARD_TEXT, GUARD_LONG, false)
    add_integer_with_range("censor-offset-ms", 0, -3600000, 3600000,
                           OFFSET_TEXT, OFFSET_LONG, true)
    add_key("censor-hotkey", "Ctrl+Shift+x", HOTKEY_TEXT, HOTKEY_LONG, false)

    add_submodule()
        set_category(CAT_AUDIO)
        set_subcategory(SUBCAT_AUDIO_AFILTER)
        set_capability("audio filter", 0)
        set_callbacks(OpenAudio, CloseAudio)
        add_shortcut("censor_audio")

    add_submodule()
        set_category(CAT_INTERFACE)
        set_subcategory(SUBCAT_INTERFACE_CONTROL)
        set_capability("interface", 0)
        set_callbacks(OpenControl, CloseControl)
        add_shortcut("censor_control")

    add_submodule()
        set_category(CAT_VIDEO)
        set_subcategory(SUBCAT_VIDEO_SUBPIC)
        set_capability("sub source", 0)
        set_callbacks(OpenOverlay, CloseOverlay)
        add_shortcut("censor_overlay")
vlc_module_end()
