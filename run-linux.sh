#!/bin/sh
# Run the launcher on this Linux box.
#
# The SDL2 dev/runtime libs live in a rootless prefix (/opt/fdata/knulli/.sdl-local,
# extracted from the Ubuntu debs - no sudo needed). This wrapper puts that prefix
# on LD_LIBRARY_PATH, sets the renderer hints for X11 sessions, and execs
# build/launcher.
#
# The hints route X11 through EGL + GLES2: Mesa's EGL does not use the server's
# GLX, llvmpipe renders on the CPU and frames go out with plain X calls. That is
# the only combination that survives a remote/forwarded display (ssh -X to
# XQuartz): GLX refuses indirect connections (BadValue) and the software
# renderer's framebuffer needs GLX or MIT-SHM, which also fails remotely
# (BadRequest). The DRI3 warnings at startup are expected. main.cpp sets the
# same hints itself on x11; the env vars here just make them explicit.
#
# The SDL hints default but can be overridden per run, e.g.:
#   SDL_RENDER_DRIVER=software ./run-linux.sh
# LAUNCHER_DEBUG defaults to on; set it empty to turn debug off for one run:
#   LAUNCHER_DEBUG= ./run-linux.sh
#
# Usage (from an ssh -X session so the window lands on your desktop):
#   ./run-linux.sh                    # normal run
#   ./run-linux.sh --no-launch        # print the launch command instead of running
#   ./run-linux.sh --snapshot out.png # render a few frames and write a PNG
DIR=$(dirname "$(readlink -f "$0")")
PREFIX=/opt/fdata/knulli/.sdl-local/usr/lib/x86_64-linux-gnu
if [ -d "$PREFIX" ]; then
    LD_LIBRARY_PATH=$PREFIX${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
    export LD_LIBRARY_PATH
fi
export SDL_VIDEO_X11_FORCE_EGL=${SDL_VIDEO_X11_FORCE_EGL:-1}
export SDL_RENDER_DRIVER=${SDL_RENDER_DRIVER:-opengles2}
# LAUNCHER_DEBUG: the launcher enables debug for any non-NULL getenv, so an
# empty value would stay "on" - unset it instead. Unset defaults to on.
if [ -z "${LAUNCHER_DEBUG+set}" ]; then
    LAUNCHER_DEBUG=1
    export LAUNCHER_DEBUG
elif [ -z "$LAUNCHER_DEBUG" ]; then
    unset LAUNCHER_DEBUG
fi
exec "$DIR/build/launcher" "$@"