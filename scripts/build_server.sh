#!/usr/bin/env bash
# Builds the (instrumented) server-only Zandronum from this repository.
# Run from anywhere inside WSL / Linux:
#   bash scripts/build_server.sh
# Result: $SERVER_BIN (see common.sh for where that is)
set -uo pipefail

source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

if ! command -v cmake >/dev/null || ! dpkg -s libsdl1.2-dev >/dev/null 2>&1; then
    echo "==> Installing build dependencies (asks for your password)"
    sudo apt-get update
    sudo apt-get install -y build-essential cmake curl libsdl1.2-dev libssl-dev \
        zlib1g-dev libbz2-dev libjpeg-dev nasm || exit 1
fi

echo "==> Configuring (server only)"
mkdir -p "$SERVER_BUILD"
cd "$SERVER_BUILD"
cmake "$ENGINE" -DSERVERONLY=ON -DCMAKE_BUILD_TYPE=Release -DNO_GTK=ON -Wno-dev > cmake.log 2>&1 \
    || { tail -30 cmake.log; echo "==> Configure FAILED (full log: $SERVER_BUILD/cmake.log)"; exit 1; }

echo "==> Compiling (first build 10-20 min, later builds usually under a minute)"
if make -j"$(nproc)" > make.log 2>&1; then
    echo "==> Done: $SERVER_BIN"
    strings zandronum-server | grep -m1 "3.2.1-r" || true
else
    grep -n "error" make.log | head -20
    echo "==> Build FAILED (full log: $SERVER_BUILD/make.log)"
    exit 1
fi
