#!/usr/bin/env bash
# ZERO-OS — install build dependencies on Raspberry Pi OS Lite (32-bit).
# Idempotent. Requires explicit run with sudo by the user:
#   sudo scripts/install-dependencies.sh
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
  echo "This script installs system packages and must be run with sudo:" >&2
  echo "  sudo $0" >&2
  exit 1
fi

apt-get update
apt-get install -y --no-install-recommends \
  build-essential cmake git ca-certificates \
  libasound2-dev \
  libgpiod-dev \
  i2c-tools

echo "Dependencies installed. ALSA and libgpiod development files are now available."
