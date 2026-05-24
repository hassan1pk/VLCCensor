# Test harness

Self-contained verification of the censor plugin. All helpers build with the
bundled toolchain (`../build/toolchain/mingw32/bin`).

## Parser unit test
```bash
gcc -O2 -o test_parse.exe test_parse.c ../src/censor_parse.c
./test_parse.exe sample.censor
```
Parses the example file and checks `censor_flags_at()` at various times,
including the edge-guard expansion.

## End-to-end timing test (video)
`make_y4m.c` writes a self-timestamping clip: each frame's brightness encodes
its source index and an 8px checkerboard makes pixelation detectable.
`analyze_yuv.c` recovers each captured frame's source time and classifies it
as normal / BLACKOUT / PIXELATE.

```bash
gcc -O2 -o make_y4m.exe make_y4m.c
gcc -O2 -o analyze_yuv.exe analyze_yuv.c
./make_y4m.exe clip.y4m

VLC_PLUGIN_PATH='D:\Programs\VLCSensor\build\install' \
"/c/Program Files (x86)/VideoLAN/VLC/vlc.exe" -I dummy --quiet --no-audio \
  --extraintf=censor_control --censor-file="$PWD/test.censor" --censor-guard-ms=300 \
  --video-filter=censor_video \
  --vout=yuv --yuv-file="$PWD/vout.yuv" --yuv-chroma=I420 --no-yuv-yuv4mpeg2 \
  clip.y4m vlc://quit
./analyze_yuv.exe vout.yuv
```
Expected: BLACKOUT covering the 1–2s window and PIXELATE covering the 3–4s
window (`test.censor`), turning on early / off late by the guard.

The `yuv` video output paces in realtime, so the polled timing is exercised
exactly as in normal playback. (The `afile` audio output does **not** pace in
realtime, so it is not a reliable audio-timing reference — audio mute is
verified to fire correctly; its precise timing rides the same shared flag that
the video test validates.)

## Generated files (not committed)
`*.exe`, `clip.y4m`, `tone.wav`, `vout.yuv`, `aout.pcm`, `clip.censor`.
