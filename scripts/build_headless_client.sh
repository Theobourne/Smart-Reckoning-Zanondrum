#!/usr/bin/env bash
# Builds a Linux Zandronum client without sound and OpenGL. It is only used
# as a headless spectator in scripts/bot_run.sh (SDL "dummy" video driver),
# so that unattended measurement runs have a connected client.
#   bash scripts/build_headless_client.sh
# Result: $CLIENT_BIN (see common.sh for where that is)
set -uo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

if ! command -v cmake >/dev/null || ! dpkg -s libsdl1.2-dev >/dev/null 2>&1; then
    echo "==> Installing build dependencies (asks for your password)"
    sudo apt-get update
    sudo apt-get install -y build-essential cmake curl libsdl1.2-dev libssl-dev \
        zlib1g-dev libbz2-dev libjpeg-dev nasm || exit 1
fi

mkdir -p "$CLIENT_BUILD"
cd "$CLIENT_BUILD"
# FMOD is proprietary and not needed with NO_SOUND; the dummy include path
# only satisfies the configure step of the (unused) output_sdl plugin.
cmake "$ENGINE" -DCMAKE_BUILD_TYPE=Release -DNO_GTK=ON -DNO_SOUND=ON -DNO_GL=ON \
    -DFMOD_INCLUDE_DIR=/usr/include -Wno-dev > cmake.log 2>&1 \
    || { tail -30 cmake.log; echo "==> Configure FAILED"; exit 1; }

echo "==> Compiling the headless client (10-20 min the first time)"
if make -j"$(nproc)" zdoom pk3 > make.log 2>&1; then
    echo "==> Done: $CLIENT_BIN"
else
    grep -n "error" make.log | head -20
    echo "==> Build FAILED (full log: $CLIENT_BUILD/make.log)"
    exit 1
fi
