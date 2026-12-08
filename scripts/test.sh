#!/usr/bin/env bash
# ZERO-OS — run the test suite. Idempotent.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"

# Some desktop environments inject an incompatible libstdc++ via
# LD_LIBRARY_PATH; the freshly built binaries need the system one.
env -u LD_LIBRARY_PATH ctest --test-dir "$BUILD_DIR" --output-on-failure "$@"
