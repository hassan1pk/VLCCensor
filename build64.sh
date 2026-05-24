#!/usr/bin/env bash
# Build the 64-bit censor plugin (for 64-bit VLC 3.0.x).
# Uses the bundled x86_64 toolchain and the 64-bit libvlccore import lib.
set -e
cd "$(dirname "$0")"

TC="build/tc64/mingw64/bin"
mkdir -p build/x64
rm -f build/x64/libcensor_plugin.dll

set +e
log="$("$TC/gcc" \
  -D__PLUGIN__ -DMODULE_STRING='"censor"' -DMODULE_SYMBOL=3_0_0f \
  -Ibuild/vlc-3.0.23/include -Isrc \
  -O2 -Wall -std=gnu11 -fpermissive -ffunction-sections -fdata-sections \
  -shared -static-libgcc -Wl,--gc-sections \
  -o build/x64/libcensor_plugin.dll \
  src/censor.c src/censor_parse.c \
  -Lbuild/lib64 -lvlccore 2>&1)"
rc=$?
set -e

echo "$log" | grep -viE 'pollfd|implicit declaration of function .poll|vlc_poll|val = poll|In file included|\^|^\s*[0-9]+ \|' || true

if [ $rc -ne 0 ] || [ ! -f build/x64/libcensor_plugin.dll ]; then
  echo "BUILD FAILED (gcc exit $rc)" >&2; exit 1
fi
echo "OK -> build/x64/libcensor_plugin.dll"
