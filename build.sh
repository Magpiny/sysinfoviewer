#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="${1:-build}"
cmake -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" -j"$(nproc)"
echo "Built SysMon binary at: $BUILD_DIR/sysmon"
