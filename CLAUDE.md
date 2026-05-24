# CLAUDE.md

Guidance for Claude Code when working in this repo. See `README.md` for the
user-facing docs; this file is the engineering context.

## What this is
A native **VLC 3.0.x plugin** that censors playback from an SRT-style `.censor`
sidecar file: `VBL` = video pixelate, `VBO` = video blackout, `AM` = audio
mute. One DLL (`libcensor_plugin.dll`) ships three modules: a video filter, an
audio filter, and an interface ("control") module.

## Hard environment constraints (verified on this machine)
- Target VLC: **3.0.23, 32-bit**, at `C:\Program Files (x86)\VideoLAN\VLC`
  (built with MinGW gcc 6.4). Must build **32-bit (i686)**.
- **No system compiler.** The toolchain is bundled and self-contained at
  `build/toolchain/mingw32/bin` (winlibs i686 MinGW-w64, gcc 16, msvcrt).
- VLC ships **no plugin headers**; they live at `build/vlc-3.0.23/include`
  (the `include/` tree from the matching VLC source tag).
- `build/lib/libvlccore.dll.a` is a **generated** import lib (from the
  installed `libvlccore.dll` via `gendef` + `dlltool`).

## Non-obvious build facts
- The plugin export symbol must be `vlc_entry__3_0_0f`. Pass
  `-DMODULE_SYMBOL=3_0_0f` (this token = the VLC 3.0 ABI version; confirm for a
  different VLC with `objdump -p <stock_plugin>.dll | grep vlc_entry`).
- Also required: `-D__PLUGIN__ -DMODULE_STRING='"censor"'`.
- `-fpermissive` is **required**: a header inline (`vlc_poll`) calls POSIX
  `poll()`, which gcc 16 otherwise treats as a hard error on Windows. The
  resulting `pollfd`/`vlc_poll` warnings are harmless (unused inline, dropped
  at `-O2`). `build.sh` filters them from the log but checks the real exit code.
- `N_()`/`_()` gettext macros are defined as identities in `censor.c` because
  `vlc_fixups.h` is not included out-of-tree.

## Commands
```bash
./build.sh                     # 32-bit -> build/libcensor_plugin.dll (Git Bash)
./build64.sh                   # 64-bit -> build/libcensor_plugin_x64.dll
```
```powershell
powershell -ExecutionPolicy Bypass -File deploy.ps1   # auto-arch install + vlcrc
```
64-bit build uses `build/tc64` (x86_64 toolchain) + `build/lib64` (64-bit
libvlccore import lib, generated from a 64-bit VLC 3.0.x `libvlccore.dll`).
`MODULE_SYMBOL=3_0_0f` is the same for 32- and 64-bit (it's version-, not
arch-, based). Both DLLs verified to load (3 modules) and to censor end-to-end.
```powershell
powershell -ExecutionPolicy Bypass -File install.ps1   # deploy (self-elevates)
```
Test WITHOUT admin by pointing VLC at the staged DLL via env var:
```bash
cp build/libcensor_plugin.dll build/install/
VLC_PLUGIN_PATH='D:\Programs\VLCSensor\build\install' \
  "/c/Program Files (x86)/VideoLAN/VLC/vlc.exe" -I dummy --no-plugins-cache --list | grep -i censor
```
Parser unit test + end-to-end timing test: see `test/README.md`. The `yuv`
video output paces in realtime and is the reliable timing harness; the `afile`
audio output does NOT pace in realtime, so don't trust it for audio timing.

## Architecture / key design decision
A VLC video filter only sees `picture->date` = the **mdate() display deadline**,
never the stream PTS — so per-frame timestamp matching is impossible. Instead:
- `censor_control` (interface) polls the input's `"time"` var every 40 ms,
  evaluates the schedule (± edge guard), and publishes active flags into a
  process-global `_Atomic unsigned current_flags`.
- `censor_video` / `censor_audio` read that atomic per frame/block and apply
  the effect (pixelate/blackout/mute).
The three modules share one mutex-guarded global (`g_state`) — safe because
they live in the same DLL. Timing is **censor-biased**: default 250 ms guard,
turns on early / off late so nothing leaks at window edges.

Hotkey toggle: `censor-hotkey` (default Ctrl+Shift+X) registers on the libvlc
`key-pressed` var and flips a runtime override (`g_state.toggle`:
-1 follow-config / 0 forced-off / 1 forced-on) so it isn't shadowed by a
command-line `censor-enabled` var.

## Files
- `src/censor.c` — the three modules, shared state, hotkey, file resolution.
- `src/censor_parse.{c,h}` — `.censor` parser, **no VLC deps** (unit-tested).
- `build.sh` / `install.ps1` / `Makefile` — build & deploy.
- `test/` — self-contained verification harness.
- `build/{toolchain,vlc-3.0.23,lib,install}` — bundled toolchain, headers,
  import lib, and the staged DLL for `VLC_PLUGIN_PATH` testing.

## Runtime requirement: software decoding
Video effects require **`avcodec-hw=none`** (hardware decoding disabled). With
HW decode (VLC default `any`), decoded frames are opaque GPU surfaces and CPU
video filters receive nothing to modify — symptom is *audio mutes but video is
unchanged* (audio is always CPU-side). This is inherent to doing real-time
pixel work in a `video filter`; there is no fix in the plugin. Documented in
README under "Important: disable hardware decoding".

## Gotchas when editing
- `var_AddCallback` returns **void** in VLC 3.x (don't test its return value).
- Video filters return the input picture modified **in place** (like marq/logo);
  no new buffer allocation in the passthrough path.
- Blackout for planar YUV sets luma=16, chroma=128; packed/RGB falls back to 0.
- Rebuilding for a different VLC means matching ALL of: headers, architecture,
  `MODULE_SYMBOL`, and regenerating `libvlccore.dll.a`.
- **The installed file MUST be named `*_plugin.dll`** — VLC's loader ignores
  any other suffix (silently, no error). `deploy.ps1`/`install.ps1` always copy
  to dest `libcensor_plugin.dll` regardless of the 32/64 source name.
- `deploy.ps1` edits `vlcrc` in the USER context and elevates ONLY for the DLL
  copy — never elevate the whole script, or `$env:APPDATA` resolves to the
  admin profile and the wrong `vlcrc` gets written.
- Extracting these multi-thousand-file zips: use .NET
  `[IO.Compression.ZipFile]::ExtractToDirectory` (~45 s), NOT `Expand-Archive`
  (minutes — it was killed mid-run during dev).
