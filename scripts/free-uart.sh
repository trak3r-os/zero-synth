#!/bin/bash
# Frees GPIO14/15 from the PL011 UART (kernel console + getty) for the panel encoder (DT = GPIO14).
# Idempotent; backs up cmdline.txt and config.txt first; never reboots.
set -euo pipefail
B=/boot/firmware; TS=$(date +%s)
cp -a $B/cmdline.txt $B/cmdline.txt.bak.zero-os-uart.$TS
cp -a $B/config.txt  $B/config.txt.bak.zero-os-uart.$TS
# 1. kernel console off the serial port (keep it a single line)
sed -i -E 's/(^| )console=(serial0|ttyAMA0),[0-9]+//' $B/cmdline.txt
sed -i -E 's/^ +//; s/  +/ /g' $B/cmdline.txt
# 2. PL011 off so its pinctrl no longer claims GPIO14/15
if ! grep -q "zero-os uart free" $B/config.txt; then
  printf '\n# >>> zero-os uart free (GPIO14/15 for the panel encoder) >>>\ndtparam=uart0=off\n# <<< zero-os uart free <<<\n' >> $B/config.txt
fi
# 3. no login getty on the port
systemctl disable --now serial-getty@ttyAMA0.service 2>&1 | tail -1 || true
echo "--- cmdline.txt:"; cat $B/cmdline.txt
echo "--- config.txt tail:"; tail -5 $B/config.txt
ls $B/*.bak.zero-os-uart.$TS
