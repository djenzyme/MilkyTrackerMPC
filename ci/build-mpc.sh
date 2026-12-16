#!/bin/bash
# Build MilkyTracker for the MPC Live III (64-bit ARM) and package it as a launcher folder.
# Run from the repository root inside debian:bookworm on 64-bit ARM (see .github/workflows/build-mpc.yml).
# usage: ci/build-mpc.sh <output dir>
#   -> <output dir>/Launchers/MilkyTracker/{launcher.json, button.png, run.sh, bin/, lib/, ...}
set -euo pipefail
OUT=$(realpath -m "${1:-out}")
ROOT=$(pwd)
WORK=$(mktemp -d)
PREFIX="$WORK/prefix"
JOBS=${JOBS:-$(nproc)}
SDL_TAG=${SDL_TAG:-release-2.30.10}
step() { echo; echo "=== $*"; }

step "SDL2 ($SDL_TAG): KMSDRM + GLES + ALSA, using the MPC's own GPU/sound libraries at run time"
git clone -q --depth 1 --branch "$SDL_TAG" https://github.com/libsdl-org/SDL "$WORK/SDL"
cmake -S "$WORK/SDL" -B "$WORK/SDL/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
	-DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_VULKAN=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=ON \
	-DSDL_KMSDRM=ON -DSDL_KMSDRM_SHARED=ON -DSDL_ALSA=ON -DSDL_ALSA_SHARED=ON -DSDL_LIBUDEV=ON \
	-DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF \
	-DSDL_STATIC=OFF -DSDL_TEST=OFF > "$WORK/sdl-cmake.log"
grep -E "SDL_KMSDRM|SDL_ALSA|OPENGLES" "$WORK/sdl-cmake.log" || true
cmake --build "$WORK/SDL/build" -j "$JOBS" > /dev/null
cmake --install "$WORK/SDL/build" > /dev/null

step "MilkyTracker (MPC=ON)"
# RtAudio (submodule) is left out on purpose: its device probing hung the MPC in the miRack port.
# Audio goes through SDL (ALSA, plughw:0,0).
cmake -S "$ROOT" -B "$WORK/mt" -DCMAKE_BUILD_TYPE=Release -DMPC=ON -DCMAKE_PREFIX_PATH="$PREFIX" \
	-DCMAKE_CXX_FLAGS="-march=armv8.2-a -mtune=cortex-a76" -DCMAKE_C_FLAGS="-march=armv8.2-a -mtune=cortex-a76" \
	| tee "$WORK/mt-cmake.log" | grep -E "MPC|SDL|ALSA|MIDI|RtAudio|LHA|ZIP|zlib|ZLIB" || true
cmake --build "$WORK/mt" --target tracker -j "$JOBS"
BIN="$WORK/mt/src/tracker/milkytracker"
strip "$BIN"

step "exit helper"
cc -O2 -Wall -o "$WORK/mpc-exit-button" mpc/mpc-exit-button.c -lasound
strip "$WORK/mpc-exit-button"

step "package"
L="$OUT/Launchers/MilkyTracker"
rm -rf "$OUT"; mkdir -p "$L/bin" "$L/lib" "$L/docs"
cp mpc/launcher/launcher.json mpc/launcher/button.png mpc/launcher/run.sh "$L/"
cp "$BIN" "$WORK/mpc-exit-button" "$L/bin/"
chmod 755 "$L/run.sh" "$L/bin/"*
cp mpc/README-MPC.md "$L/README-MPC.md"
cp COPYING "$L/COPYING.txt"
cp docs/MilkyTracker.html docs/FAQ.html "$L/docs/"
{
	echo "MilkyTracker for the MPC Live III, $(tr -d ' \r\n' < mpc/VERSION)"
	echo "Source (GPLv3): https://github.com/${GITHUB_REPOSITORY:-djenzyme/MilkyTrackerMPC}"
	echo "Commit: $(git rev-parse HEAD 2>/dev/null || echo unknown)"
	echo "Based on MilkyTracker https://github.com/milkytracker/MilkyTracker"
	echo "SDL: $SDL_TAG (zlib licence) https://github.com/libsdl-org/SDL"
} > "$L/SOURCE.txt"

# Bundle every shared library that isn't part of the MPC's own system (the root filesystem is
# read-only and nearly full, so nothing can be installed there).
SYSTEM_LIBS='^(linux-vdso|ld-linux|libc|libm|libdl|libpthread|librt|libstdc\+\+|libgcc_s|libasound)\.'
for lib in $(ldd "$BIN" | awk '/=> \//{print $3}'); do
	name=$(basename "$lib")
	if echo "$name" | grep -Eq "$SYSTEM_LIBS"; then continue; fi
	cp -L "$lib" "$L/lib/$name"
	echo "bundled $name"
done
# SDL loads these at run time (dlopen), from the MPC itself: libGLESv2, libEGL, libgbm, libdrm, libasound, libudev

step "checks"
file "$L/bin/milkytracker"
file "$L/bin/milkytracker" | grep -q aarch64 || { echo "not 64-bit ARM"; exit 1; }
echo "libraries needed:"; readelf -d "$L/bin/milkytracker" | grep NEEDED
newest=$( (objdump -T "$L/bin/milkytracker"; for f in "$L/lib/"*; do objdump -T "$f"; done) \
	| grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
echo "newest glibc symbol: $newest (MPC has 2.39)"
newestcxx=$( (objdump -T "$L/bin/milkytracker"; for f in "$L/lib/"*; do objdump -T "$f"; done) \
	| grep -o 'GLIBCXX_[0-9.]*' | sort -uV | tail -1)
echo "newest libstdc++ symbol: $newestcxx (MPC has 3.4.32)"
du -sh "$L"
find "$L" -type f | sort
