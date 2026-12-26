#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")"
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build build-linux --parallel 4
ctest --test-dir build-linux --output-on-failure
echo "Run: ./build-linux/bin/RadarDesk"
