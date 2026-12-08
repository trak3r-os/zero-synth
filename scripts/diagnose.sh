#!/usr/bin/env bash
# ZERO-OS — device diagnostics. Safe: read-only. Run on the Raspberry Pi Zero.
# Usage: scripts/diagnose.sh [--json]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"

echo "== ZERO-OS diagnose =="
echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "uname: $(uname -a)"
echo "arch: $(uname -m)  cpu: $(grep -m1 'model name\|Processor' /proc/cpuinfo || true)"
echo "mem: $(free -m | awk '/^Mem:/{print $2" MB total, "$4" MB free"}')"
echo "active profile: $(sed -n 's/^profile=\(audioface\|standalone\).*/\1/p' /etc/zero-os/zero-os.conf 2>/dev/null || echo '(unset; default audioface)')"
echo "usb gadget configfs:"
ls /sys/kernel/config/usb_gadget 2>/dev/null || echo "  (none)"
echo "otg role: $(cat /sys/class/usb_role/usb0/role 2>/dev/null || echo unknown)"
echo "dwc2 dr_mode: $(cat /sys/devices/platform/soc/20980000.usb/dr_mode 2>/dev/null || echo unknown)"
echo "undervoltage: $(vcgencmd get_throttled 2>/dev/null || dmesg 2>/dev/null | grep -i 'under-voltage' | tail -1 || echo unknown)"
echo "systemd unit status:"
systemctl status zero-os.service --no-pager 2>/dev/null || echo "  (zero-os.service not installed/enabled)"

BIN="$BUILD_DIR/tools/zero-usb-diag"
if [[ -x "$BIN" ]]; then
  env -u LD_LIBRARY_PATH "$BIN" "$@"
else
  echo "zero-usb-diag not built; run scripts/build.sh first" >&2
fi
