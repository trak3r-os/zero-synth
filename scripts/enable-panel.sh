#!/bin/bash
# ZERO-OS — enable the local OLED + encoder panel on the Pi Zero.
# Idempotent; run with sudo; backs up config.txt first; never reboots (a reboot
# is needed for /dev/i2c-1). Adds a systemd drop-in that starts the daemon with
# --panel and the i2c/gpio groups. Afterwards run scripts/free-uart.sh if the
# encoder DT line is on GPIO14 (it is claimed by the serial console otherwise).
# NOTE: the drop-in replaces ExecStart; keep it in step with systemd/zero-os.service.
set -euo pipefail
[[ $EUID -eq 0 ]] || { echo "Run with sudo: sudo $0" >&2; exit 1; }
B=/boot/firmware
cp -a $B/config.txt $B/config.txt.bak.zero-os-i2c.$(date +%s)
grep -q "^dtparam=i2c_arm=on" $B/config.txt || sed -i 's/^#dtparam=i2c_arm=on/dtparam=i2c_arm=on/' $B/config.txt
grep -q "^dtparam=i2c_arm=on" $B/config.txt || printf '\ndtparam=i2c_arm=on\n' >> $B/config.txt
echo i2c-dev > /etc/modules-load.d/zero-os-i2c.conf
install -d /etc/systemd/system/zero-os.service.d
cat > /etc/systemd/system/zero-os.service.d/panel.conf <<'UNIT'
# Local OLED + encoder panel (added by scripts/enable-panel.sh; see docs/PANEL.md).
[Service]
SupplementaryGroups=i2c gpio
ExecStart=
ExecStart=/opt/zero-os/bin/zero-os-daemon --engine ${ZERO_ENGINE} --pcm ${ZERO_PCM} --require-alsa --no-link --panel
UNIT
systemctl daemon-reload
echo "Done. Reboot to create /dev/i2c-1."
