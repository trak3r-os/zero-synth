#!/usr/bin/env bash
# ZERO-OS — prepare the Raspberry Pi Zero as USB Host (TRACK3R Mode).
# On Pi Zero the OTG port defaults to host when no gadget overlay is active.
# This script verifies/loads the host-side modules and reports attached
# devices. Read-only; safe to run without sudo for the checks, but module
# loading needs sudo.
set -euo pipefail

if [[ $EUID -eq 0 ]]; then
  modprobe usbhost 2>/dev/null || true
  modprobe uas 2>/dev/null || true
fi

echo "== USB host check =="
ROLE=$(cat /sys/class/usb_role/usb0/role 2>/dev/null || echo unknown)
echo "OTG role: $ROLE (want: host)"
echo "Attached USB devices:"
for d in /sys/bus/usb/devices/*; do
  [[ -f "$d/idVendor" ]] || continue
  name="$(cat "$d/idVendor" 2>/dev/null):$(cat "$d/idProduct" 2>/dev/null)"
  desc="$(cat "$d/product" 2>/dev/null || echo '')"
  echo "  $(basename "$d"): $name $desc"
done
echo "ALSA seq clients (MIDI devices visible to ZERO-OS):"
cat /proc/asound/seq/clients 2>/dev/null | grep -E "Client|Port" | head -20 || echo "  (none)"
