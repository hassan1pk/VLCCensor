# Makefile for the VLC "censor" plugin (VLC 3.0.x, 32-bit / i686 MinGW-w64)
#
# Usage (from a shell with the bundled toolchain on PATH):
#   make            # build build/libcensor_plugin.dll
#   make install    # copy into VLC's plugins folder (needs write perms)
#   make clean
#
# Override these on the command line if your layout differs.

# --- toolchain ---------------------------------------------------------------
TC      ?= build/toolchain/mingw32/bin
CC      := $(TC)/gcc

# --- VLC bits we built earlier ----------------------------------------------
VLC_INC ?= build/vlc-3.0.23/include
VLC_LIB ?= build/lib
# API-version token baked into the export symbol vlc_entry__3_0_0f
MODULE_SYMBOL ?= 3_0_0f

VLC_DIR ?= C:/Program Files (x86)/VideoLAN/VLC
PLUGINDIR ?= $(VLC_DIR)/plugins/misc

# --- flags -------------------------------------------------------------------
CPPFLAGS := -D__PLUGIN__ -DMODULE_STRING=\"censor\" -DMODULE_SYMBOL=$(MODULE_SYMBOL) \
            -I$(VLC_INC) -Isrc
CFLAGS   := -O2 -Wall -Wextra -std=gnu11 -ffunction-sections -fdata-sections
LDFLAGS  := -shared -static-libgcc -Wl,--gc-sections \
            -L$(VLC_LIB) -lvlccore

SRC := src/censor.c src/censor_parse.c
OUT := build/libcensor_plugin.dll

all: $(OUT)

$(OUT): $(SRC) src/censor_parse.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(SRC) $(LDFLAGS)

install: $(OUT)
	@mkdir -p "$(PLUGINDIR)"
	cp "$(OUT)" "$(PLUGINDIR)/libcensor_plugin.dll"
	@echo "Installed to $(PLUGINDIR). Regenerate the plugin cache:"
	@echo '  "$(VLC_DIR)/vlc-cache-gen.exe" "$(VLC_DIR)/plugins"'

clean:
	rm -f $(OUT)

.PHONY: all install clean
