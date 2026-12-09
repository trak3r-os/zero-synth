#!/usr/bin/env bash
# ZERO-OS — reverse scripts/install.sh. Must be run with sudo.
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
  echo "Run with sudo: sudo $0" >&2
  exit 1
fi

PREFIX="${PREFIX:-/opt/zero-os}"

systemctl disable zero-os.service 2>/dev/null || true
systemctl stop zero-os.service 2>/dev/null || true
systemctl disable --now zero-usb-mode.path 2>/dev/null || true
systemctl disable zero-usb-mode.service 2>/dev/null || true
rm -f /etc/systemd/system/zero-usb-mode.path /etc/systemd/system/zero-usb-mode.service
rm -f /etc/systemd/system/zero-os.service
systemctl daemon-reload
rm -rf "$PREFIX"
echo "ZERO-OS uninstalled (service removed, $PREFIX deleted)."
