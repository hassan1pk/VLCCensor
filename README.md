# VLC Censor Plugin

A native VLC 3.0.x plugin that **blurs/blacks out video and mutes audio** over
time ranges you specify in a sidecar `.censor` file (SRT-style). Think of it as
"subtitles, but for censoring".

Built and verified against **VLC 3.0.23, 32-bit** on Windows.

---

## The `.censor` file format

Same block structure as an `.srt` subtitle file. Each block has an optional
index line, a timing line, then one flag per line:

```
1
00:00:39,789 --> 00:00:42,124
VBL
AM

2
00:00:42,167 --> 00:00:45,127
VBO
AM

3
00:00:45,920 --> 00:00:48,422
AM
```

Flags (one or more per block):

| Flag  | Effect                         |
|-------|--------------------------------|
| `VBL` | **V**ideo **bl**ur (pixelate)  |
| `VBO` | **V**ideo **b**lack**o**ut     |
| `AM`  | **A**udio **m**ute             |

Notes:
- The index line is optional; blocks may also be separated by blank lines only.
- Times accept `HH:MM:SS,mmm` or `HH:MM:SS.mmm`. A UTF-8 BOM is tolerated.
- If both `VBO` and `VBL` are present in the same window, blackout wins.
- Unknown flag lines are ignored; malformed blocks are skipped (logged).

### How the file is found
1. If the **Censor file** option is set, that file is used.
2. Otherwise a file next to the media with the same name and a `.censor`
   extension is loaded automatically (e.g. `Movie.mkv` → `Movie.censor`).
3. If neither exists, nothing is censored.

---

## Install

Two prebuilt DLLs ship in `build/`:
- `build/x86/libcensor_plugin.dll` — for **32-bit** VLC (`Program Files (x86)`)
- `build/x64/libcensor_plugin.dll` — for **64-bit** VLC (`Program Files`)

### One-step (recommended)
`deploy.ps1` auto-detects your VLC's architecture, installs the matching DLL
(refreshing the plugin cache), **and** writes the four required options into
your per-user `vlcrc`. Close VLC first, then:
```powershell
powershell -ExecutionPolicy Bypass -File deploy.ps1
```
It edits `vlcrc` as you (the current user) and elevates only for the DLL copy.
Use `-NoConfig` to install the DLL but leave settings alone.

### Manual
```powershell
powershell -ExecutionPolicy Bypass -File install.ps1   # 32-bit DLL + cache only
```
then enable the options yourself (below). To (re)build first: `./build.sh`
(32-bit) or `./build64.sh` (64-bit), in Git Bash from the project root.

## Building from source

### Requirements

| Tool | Purpose | How to get |
|------|---------|------------|
| **Git for Windows** | Provides Git Bash to run `build.sh` / `build64.sh` | [git-scm.com](https://git-scm.com/download/win) |
| **PowerShell** | Runs `deploy.ps1` / `install.ps1` | Built into Windows — nothing to install |

That's it. Everything else is bundled in the repository:

- **Compiler (32-bit):** MinGW-w64 i686 gcc 16 at `build/toolchain/`
- **Compiler (64-bit):** MinGW-w64 x86_64 gcc 16 at `build/tc64/`
- **VLC plugin headers:** VLC 3.0.23 `include/` tree at `build/vlc-3.0.23/`
- **Import libraries:** pre-generated `libvlccore.dll.a` at `build/lib/` (32-bit) and `build/lib64/` (64-bit)

No system MinGW, MSVC, or VLC SDK installation is required.

### Compile

Open Git Bash in the project root and run:

```bash
./build.sh      # 32-bit → build/x86/libcensor_plugin.dll
./build64.sh    # 64-bit → build/x64/libcensor_plugin.dll
```

Then install with `deploy.ps1` or `install.ps1` as described above.

### Updating an existing installation

After editing the source:

1. **Build** — run `./build.sh` and/or `./build64.sh` in Git Bash.
2. **Close VLC** completely (VLC rewrites its config on exit and locks the plugin DLL while running).
3. **Deploy** — run the same script you used to install:
   ```powershell
   powershell -ExecutionPolicy Bypass -File deploy.ps1
   ```
   This copies the new DLL and refreshes the plugin cache. Settings in `vlcrc` are left unchanged on subsequent runs because the keys are already present.

If you only want to copy the DLL without touching `vlcrc`:
```powershell
powershell -ExecutionPolicy Bypass -File deploy.ps1 -NoConfig
```

---

## Enable it in VLC (only if you didn't use deploy.ps1)

Open **Tools ▸ Preferences**, switch **Show settings** to **All**, then:

- **Interface ▸ Main interfaces** → in *Extra interface modules* add
  `censor_control` (this is what reads/parses the `.censor` file).
- **Video ▸ Filters** → tick the **Censor** video filter.
- **Audio ▸ Filters** → tick the **Censor** audio filter.
- **Video ▸ Subtitles/OSD ▸ Sub-picture sources** → add `censor_overlay`
  (enables blackout with hardware decoding; VBL falls back to blackout when HW
  decode is active).
- **Input/Codecs ▸ Hardware-accelerated decoding → Disable** (only required
  for the *blur/pixelate* effect — blackout works either way via the overlay).

Restart VLC. From then on, censoring is automatic for any media that has a
matching `.censor` file.

> **Compatibility:** the DLLs are pinned to the VLC **3.0.x** ABI. They work on
> any 3.0.x of the matching architecture, but not on VLC 4.x/2.x (rebuild
> needed — see "Rebuilding for a different VLC").

> You can also run it ad-hoc from the command line without changing settings:
> ```
> vlc --extraintf=censor_control --video-filter=censor_video \
>     --audio-filter=censor_audio "Movie.mkv"
> ```

---

## Options

Found under the video filter's settings in Preferences (All), or as
command-line switches:

| Setting          | Switch                  | Default | Meaning |
|------------------|-------------------------|---------|---------|
| Enable censoring | `--censor-enabled`      | on      | Master on/off. Turn off to pass everything through. |
| Censor file      | `--censor-file=<path>`  | (auto)  | Explicit `.censor` path (has a **Browse** button in Preferences). Empty = auto-detect by filename. |
| Edge guard (ms)  | `--censor-guard-ms=N`   | 250     | Expands every window by N ms on each side so nothing leaks at boundaries. |
| Timeline offset  | `--censor-offset-ms=N`  | 0       | Shift all windows by N ms (positive = later). For media whose timestamps don't start at 0. |
| Toggle hotkey    | `--censor-hotkey=<key>` | Ctrl+Shift+x | Key that turns censoring on/off **during playback**. |

### Turning it off
- **Live, during playback:** press the toggle hotkey (default **Ctrl+Shift+X**)
  — flips censoring on/off instantly. The override lasts until VLC restarts,
  after which the master switch's saved value applies again. (Key events reach
  the plugin when a video window is focused.)
- Quick/persistent: untick the master **Enable censoring** option
  (or `--no-censor-enabled`).
- Fully: untick the video/audio filters and remove `censor_control` from the
  extra interface modules.

---

## Hardware decoding and video effects

The plugin includes a **`censor_overlay`** sub-picture module that composites a
solid black frame on top of the video at VLC's display layer — after hardware
decoding — so **blackout (`VBO`) works regardless of the `avcodec-hw` setting**.

**Blur/pixelate (`VBL`) still requires software decoding.** With hardware
decoding enabled, `VBL` automatically falls back to blackout (same visual
protection, just not blurred). If you need the pixelate effect, disable HW
decoding:

**Preferences ▸ (Show settings: All) ▸ Input/Codecs ▸
Hardware-accelerated decoding → Disable**, or set `avcodec-hw=none`.

`deploy.ps1` sets `avcodec-hw=none` by default so blur works out of the box.
If you want HW decoding (lower CPU usage, useful for 4K), remove or change that
setting — blackout will still work, only blur is affected.

---

## How it works (design notes)

A VLC video filter only ever sees a frame's *display deadline* (the `mdate()`
clock), never the media's stream timestamp, so per-frame timestamp matching
isn't possible. Instead:

- **`censor_control`** (interface module) polls the input's real playback
  position every 40 ms, evaluates the `.censor` schedule (± the edge guard),
  and publishes the currently-active flags.
- **`censor_video`** / **`censor_audio`** (filters) read those flags on every
  frame/audio block and apply blackout / pixelate / mute.

This makes timing robust across seeking and pausing. Because detection is
polled, effects switch within ~40 ms plus the edge guard — the guard is biased
so censoring turns **on slightly early and off slightly late** (never leaks).

The three modules ship in one DLL (`libcensor_plugin.dll`) and share a small
mutex-guarded global state.

---

## Project layout

```
src/censor.c        the three modules + shared state
src/censor_parse.c  the .censor parser (no VLC deps; unit-tested)
src/censor_parse.h
build.sh            compile the 32-bit DLL with the bundled toolchain
build64.sh          compile the 64-bit DLL
install.ps1         install 32-bit DLL into VLC (+ cache refresh), self-elevating
deploy.ps1          one-step: auto-detect arch, install DLL + write vlcrc settings
Makefile            alternative build (needs make + a unix-y shell)
test/               self-contained verification harness (see test/README)
build/toolchain/    bundled 32-bit MinGW-w64 (gcc 16, i686, msvcrt)
build/tc64/         bundled 64-bit MinGW-w64 (gcc 16, x86_64, msvcrt)
build/vlc-3.0.23/   VLC plugin headers (source tree, include/ only)
build/lib/          generated 32-bit libvlccore import library
build/lib64/        generated 64-bit libvlccore import library
```

## Rebuilding for a different VLC

This plugin is pinned to the VLC 3.0.x ABI (export symbol `vlc_entry__3_0_0f`)
and 32-bit. For a different VLC build you must match: the headers
(`build/vlc-3.0.23/include` from the matching source tag), the architecture
(use an `x86_64` toolchain for 64-bit VLC), and regenerate
`build/lib/libvlccore.dll.a` from that VLC's `libvlccore.dll`
(`gendef libvlccore.dll && dlltool -d libvlccore.def -l libvlccore.dll.a -D libvlccore.dll`).
