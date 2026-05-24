#!/usr/bin/env bash
# Build the censor plugin DLL. Run from the project root in a shell that can
# reach the bundled toolchain (e.g. Git Bash). No system MinGW required.
set -e
cd "$(dirname "$0")"

TC="build/toolchain/mingw32/bin"
mkdir -p build/x86
rm -f build/x86/libcensor_plugin.dll

# Compile; capture the real exit status (the known-harmless vlc_poll/pollfd
# warnings from a header inline are filtered from the displayed log only).
set +e
log="$("$TC/gcc" \
  -D__PLUGIN__ -DMODULE_STRING='"censor"' -DMODULE_SYMBOL=3_0_0f \
  -Ibuild/vlc-3.0.23/include -Isrc \
  -O2 -Wall -std=gnu11 -fpermissive -ffunction-sections -fdata-sections \
  -shared -static-libgcc -Wl,--gc-sections \
  -o build/x86/libcensor_plugin.dll \
  src/censor.c src/censor_parse.c \
  -Lbuild/lib -lvlccore 2>&1)"
rc=$?
set -e

echo "$log" | grep -viE 'pollfd|implicit declaration of function .poll|vlc_poll|val = poll|In file included|\^|^\s*[0-9]+ \|' || true

if [ $rc -ne 0 ] || [ ! -f build/x86/libcensor_plugin.dll ]; then
  echo "BUILD FAILED (gcc exit $rc)" >&2; exit 1
fi
echo "OK -> build/x86/libcensor_plugin.dll"
