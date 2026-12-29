#!/usr/bin/env bash
# ZERO-OS — enable I2C and check GPIO config on Raspberry Pi OS Lite.
# Idempotent. Run with sudo. Backs up raspi-config state by using
# non-destructive commands only.
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
  echo "Run with sudo: sudo $0" >&2
  exit 1
fi

# Enable I2C (idempotent via raspi-config nonint).
raspi-config nonint do_i2c 0 2>/dev/null || true

# Load i2c-dev module now.
modprobe i2c-dev 2>/dev/null || true
echo "i2c-dev module loaded: $(ls /dev/i2c-* 2>/dev/null || echo 'no /dev/i2c-* yet, reboot may be needed')"

# Quick OLED probe on bus 1 at 0x3C.
if command -v i2cdetect >/dev/null; then
  echo "Scanning I2C bus 1:"
  i2cdetect -y 1 2>/dev/null || echo "  (scan failed)"
else
  echo "i2c-tools not installed; run scripts/install-dependencies.sh"
fi

echo "GPIO pins used by ZERO-OS: GPIO2/3 (I2C OLED), GPIO4/14/17 (encoder CLK/DT/KEY)."
echo "GPIO14 is the serial console until sudo scripts/free-uart.sh has run."
echo "I2S DAC (optional): BCK GPIO18, LRCK GPIO19, DIN GPIO21, SCK to GND. See docs/PINOUT.md."
