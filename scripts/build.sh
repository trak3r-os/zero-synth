#!/usr/bin/env bash
# ZERO-OS — build script. Idempotent. Safe to run repeatedly.
# Usage: scripts/build.sh [Release|Debug] [build-dir]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_TYPE="${1:-Release}"
BUILD_DIR="${2:-$ROOT/build}"

cd "$ROOT"
cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
cmake --build "$BUILD_DIR" -j "$(nproc)"

echo "Build finished: $BUILD_DIR"
echo "Run tests with:  cd $BUILD_DIR && ctest --output-on-failure"
