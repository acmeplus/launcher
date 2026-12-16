# Plain Makefile build for the launcher.
#
# Cross-compiling works by overriding the toolchain variables, e.g. with the
# knulli buildroot toolchains:
#
#   make CXX=<host>/bin/arm-buildroot-linux-gnueabihf-g++ \
#        PKG_CONFIG=<host>/bin/pkg-config \
#        PKG_CONFIG_SYSROOT_DIR=<host>/arm-buildroot-linux-gnueabihf/sysroot \
#        PKG_CONFIG_LIBDIR=<host>/arm-buildroot-linux-gnueabihf/sysroot/usr/lib/pkgconfig
#
# Buildroot itself does this for us (see package/utils/launcher/launcher.mk).

CXX      ?= g++
PKG_CONFIG ?= pkg-config

# -std stays out of CXXFLAGS so a buildroot-provided CXXFLAGS is preserved.
STD      ?= -std=c++17
CXXFLAGS ?= -O2 -pipe -Wall -Wextra
CFLAGS   ?=
LDFLAGS  ?=

# The binary goes into build/ so the app directory (config.ini, assets/, ...)
# stays one level above it while developing.
BUILD_DIR ?= build

# SDL2 discovery: pkg-config when available, plain -l flags otherwise.
SDL_CFLAGS := $(shell $(PKG_CONFIG) --cflags sdl2 SDL2_image SDL2_ttf SDL2_mixer 2>/dev/null)
SDL_LIBS   := $(shell $(PKG_CONFIG) --libs  sdl2 SDL2_image SDL2_ttf SDL2_mixer 2>/dev/null)
ifeq ($(SDL_LIBS),)
  # No pkg-config (or SDL2 installed without a .pc file).
  # Fall back to the Homebrew SDL2 locations on macOS, plain -l elsewhere.
  ifeq ($(shell uname -s),Darwin)
    BREW_PREFIX ?= $(shell command -v brew 2>/dev/null >/dev/null && brew --prefix)
    SDL_CFLAGS  = -I$(BREW_PREFIX)/include/SDL2
    SDL_LIBS    = -L$(BREW_PREFIX)/lib -lSDL2 -lSDL2_image -lSDL2_ttf -lSDL2_mixer
  else
    SDL_CFLAGS  =
    SDL_LIBS    = -lSDL2 -lSDL2_image -lSDL2_ttf -lSDL2_mixer
  endif
endif

# Video previews: the focused cover-flow card plays its clip through an
# ffmpeg subprocess (src/video.h). 1 = compile in (the default - the pipe
# backend links nothing extra, and a missing/broken ffmpeg binary at runtime
# just means the still cover stays); 0 = compile out entirely (null object,
# the launcher behaves exactly as before).
VIDEO ?= 1
ifeq ($(VIDEO),1)
  VIDEO_FLAGS := -DLAUNCHER_VIDEO
endif

# Phase 1: the launcher plus the menu and view panels. Restore the full list as
# more sources land: src/ui.cpp src/rom.cpp src/cover.cpp
SRCS = src/main.cpp src/menu.cpp src/view.cpp
HDRS = src/lib.h src/ui.h src/config.h src/alias.h src/menu.h src/view.h src/wifi.h src/bluetooth.h src/music.h src/api.h src/video.h src/display.h

launcher: $(SRCS) $(HDRS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(STD) $(CXXFLAGS) $(CFLAGS) $(SDL_CFLAGS) $(VIDEO_FLAGS) -o $(BUILD_DIR)/launcher $(SRCS) $(SDL_LIBS) $(LDFLAGS)

run: launcher
	./$(BUILD_DIR)/launcher

clean:
	rm -f $(BUILD_DIR)/launcher launcher

.PHONY: run clean
