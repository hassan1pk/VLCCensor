/*
 * censor_parse.c : SRT-style .censor parser. No VLC dependencies.
 */
#include "censor_parse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ---- small helpers ---------------------------------------------------- */

/* Parse "HH:MM:SS,mmm" (or '.' as decimal sep, optional ms). Returns the
 * time in microseconds, or -1 on failure. Tolerates leading whitespace. */
static int64_t parse_timestamp(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;

    int h = 0, m = 0, sec = 0, ms = 0;
    int consumed = 0;

    /* HH:MM:SS first */
    if (sscanf(s, "%d:%d:%d%n", &h, &m, &sec, &consumed) < 3)
        return -1;
    s += consumed;

    /* optional ,mmm or .mmm */
    if (*s == ',' || *s == '.')
    {
        s++;
        /* read up to 3 digits as milliseconds */
        int digits = 0;
        ms = 0;
        while (digits < 3 && isdigit((unsigned char)*s))
        {
            ms = ms * 10 + (*s - '0');
            s++; digits++;
        }
        while (digits < 3) { ms *= 10; digits++; }   /* pad e.g. ",5" -> 500 */
    }

    if (m < 0 || m > 59 || sec < 0 || sec > 59 || h < 0)
        return -1;

    int64_t total = (int64_t)h * 3600 + m * 60 + sec;
    return total * 1000000 + (int64_t)ms * 1000;
}

/* Returns 1 if the (already trimmed) line is non-empty and all ASCII digits. */
static int is_index_line(const char *s)
{
    if (!*s) return 0;
    for (const char *p = s; *p; p++)
        if (!isdigit((unsigned char)*p)) return 0;
    return 1;
}

/* Map a flag token to its bit, or 0 if unrecognised. Case-insensitive. */
static unsigned flag_from_token(const char *tok)
{
    if (!strcasecmp(tok, "VBL")) return CENSOR_FLAG_VBL;
    if (!strcasecmp(tok, "VBO")) return CENSOR_FLAG_VBO;
    if (!strcasecmp(tok, "AM"))  return CENSOR_FLAG_AM;
    return 0;
}

static int cmp_entry(const void *a, const void *b)
{
    int64_t sa = ((const censor_entry_t *)a)->start_us;
    int64_t sb = ((const censor_entry_t *)b)->start_us;
    return (sa > sb) - (sa < sb);
}

/* ---- growable entry vector -------------------------------------------- */

typedef struct {
    censor_entry_t *data;
    size_t count, cap;
} vec_t;

static int vec_push(vec_t *v, censor_entry_t e)
{
    if (v->count == v->cap)
    {
        size_t ncap = v->cap ? v->cap * 2 : 16;
        censor_entry_t *nd = realloc(v->data, ncap * sizeof(*nd));
        if (!nd) return -1;
        v->data = nd; v->cap = ncap;
    }
    v->data[v->count++] = e;
    return 0;
}

/* ---- public API ------------------------------------------------------- */

int censor_parse_buffer(const char *buf, size_t len,
                        censor_schedule_t *sched, int *out_errors)
{
    vec_t vec = {0};
    int errors = 0;

    /* current block accumulator */
    int      have_time = 0;
    int64_t  cur_start = 0, cur_end = 0;
    unsigned cur_flags = 0;

    size_t i = 0;
    char line[512];

    /* iterate lines manually so we don't mutate the caller's buffer */
    while (1)
    {
        int at_eof = (i >= len);

        /* read one logical line into `line` */
        size_t n = 0;
        while (i < len && buf[i] != '\n')
        {
            if (n < sizeof(line) - 1) line[n++] = buf[i];
            i++;
        }
        if (i < len) i++;            /* skip '\n' */
        line[n] = '\0';

        /* trim trailing CR and surrounding whitespace */
        char *start = line;
        while (*start == ' ' || *start == '\t') start++;
        size_t sl = strlen(start);
        while (sl > 0 && (start[sl-1] == '\r' || start[sl-1] == ' ' ||
                          start[sl-1] == '\t'))
            start[--sl] = '\0';

        if (*start == '\0')
        {
            /* blank line: finalize current block */
            if (have_time)
            {
                if (cur_end >= cur_start && cur_flags != 0)
                {
                    censor_entry_t e = { cur_start, cur_end, cur_flags };
                    if (vec_push(&vec, e)) { free(vec.data); return -2; }
                }
                else
                    errors++;
            }
            have_time = 0; cur_flags = 0;
        }
        else if (strstr(start, "-->"))
        {
            char *arrow = strstr(start, "-->");
            int64_t a = parse_timestamp(start);
            int64_t b = parse_timestamp(arrow + 3);
            if (a >= 0 && b >= 0)
            {
                cur_start = a; cur_end = b; have_time = 1;
            }
            else
            {
                errors++; have_time = 0;
            }
        }
        else if (is_index_line(start))
        {
            /* sequence index - ignore */
        }
        else
        {
            unsigned f = flag_from_token(start);
            if (f) cur_flags |= f;
            /* unknown non-empty tokens are ignored silently */
        }

        if (at_eof) break;
    }

    /* finalize a trailing block with no terminating blank line */
    if (have_time && cur_end >= cur_start && cur_flags != 0)
    {
        censor_entry_t e = { cur_start, cur_end, cur_flags };
        if (vec_push(&vec, e)) { free(vec.data); return -2; }
    }
    else if (have_time)
        errors++;

    if (vec.count)
        qsort(vec.data, vec.count, sizeof(*vec.data), cmp_entry);

    sched->entries = vec.data;
    sched->count   = vec.count;
    if (out_errors) *out_errors = errors;
    return 0;
}

int censor_parse_file(const char *path, censor_schedule_t *sched,
                      int *out_errors)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return -1; }

    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return -2; }

    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = '\0';

    /* skip a UTF-8 BOM if present */
    const char *p = buf;
    size_t plen = got;
    if (got >= 3 && (unsigned char)buf[0] == 0xEF &&
        (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF)
    {
        p += 3; plen -= 3;
    }

    int rc = censor_parse_buffer(p, plen, sched, out_errors);
    free(buf);
    return rc;
}

void censor_schedule_clear(censor_schedule_t *sched)
{
    if (!sched) return;
    free(sched->entries);
    sched->entries = NULL;
    sched->count = 0;
}

unsigned censor_flags_at(const censor_schedule_t *sched,
                         int64_t time_us, int64_t guard_us)
{
    unsigned flags = 0;
    if (!sched || !sched->entries) return 0;

    for (size_t k = 0; k < sched->count; k++)
    {
        const censor_entry_t *e = &sched->entries[k];
        /* entries sorted by start: once a window starts after our time
         * (even allowing the guard), nothing later can match. */
        if (e->start_us - guard_us > time_us)
            break;
        if (time_us >= e->start_us - guard_us &&
            time_us <= e->end_us + guard_us)
            flags |= e->flags;
    }
    return flags;
}
