#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
echo "[OK] Built $(pwd)/build/desk2xr-host"
