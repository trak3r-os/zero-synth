#!/usr/bin/env bash
# ZERO-OS — configure the Raspberry Pi Zero OTG port as a USB Gadget
# (USB MIDI + UAC2 audio device) via ConfigFS/libcomposite.
# Run with sudo after the peripheral-mode controller is available.
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
  echo "Run with sudo: sudo $0" >&2
  exit 1
fi

GADGET="zero_os"
CFG=/sys/kernel/config/usb_gadget

controllers=(/sys/class/udc/*)
if (( ${#controllers[@]} != 1 )) || [[ ! -d "${controllers[0]}" ]]; then
  echo "Expected one USB device controller with dwc2 in peripheral mode" >&2
  exit 1
fi
UDC=${controllers[0]##*/}

if [[ -f "$CFG/$GADGET/UDC" && "$(< "$CFG/$GADGET/UDC")" == "$UDC" ]]; then
  echo "ZERO-OS gadget is already bound to $UDC"
  exit 0
fi
if [[ -r "${controllers[0]}/function" && -n "$(< "${controllers[0]}/function")" ]]; then
  echo "USB device controller in use by $(< "${controllers[0]}/function")" >&2
  exit 1
fi

modprobe libcomposite
if ! mountpoint -q /sys/kernel/config; then
  mount -t configfs configfs /sys/kernel/config
fi

# 2. Create the composite gadget.
mkdir -p "$CFG/$GADGET"
cd "$CFG/$GADGET"

echo 0x1d6b > idVendor   # Linux Foundation
echo 0x0104 > idProduct  # Multifunction Composite Gadget

echo "0x0200" > bcdUSB
echo "0x0100" > bcdDevice

mkdir -p strings/0x409
echo "ZERO-OS" > strings/0x409/manufacturer
echo "ZERO-OS Synth" > strings/0x409/product
echo "000001" > strings/0x409/serialnumber

# USB MIDI function (f_midi).
if [[ ! -d functions/midi.usb0 ]]; then
  mkdir -p functions/midi.usb0
fi

# UAC2 audio function (f_uac2): stereo playback, 44,100 Hz, S16_LE — the
# profile the Tracker's USB RETURN captures on the Audioface host.
if [[ ! -d functions/uac2.usb0 ]]; then
  mkdir -p functions/uac2.usb0
fi
# Playback (device -> host) stream parameters.
echo 0x3 > functions/uac2.usb0/p_chmask      # stereo
echo 44100 > functions/uac2.usb0/p_srate      # 44.1 kHz
echo 2 > functions/uac2.usb0/p_ssize          # 2 bytes (S16_LE)
# Disable the host-to-device audio stream explicitly.
echo 0 > functions/uac2.usb0/c_chmask

# Configuration: link both functions.
if [[ ! -d configs/c.1 ]]; then
  mkdir -p configs/c.1/strings/0x409
  echo "MIDI + UAC2 audio" > configs/c.1/strings/0x409/configuration
  echo 250 > configs/c.1/MaxPower
fi
# Order matters: link UAC2 BEFORE MIDI. Measured on hardware (Pi Zero, kernel 6.18, Linux x86_64
# host): with MIDI first, snd-usb-audio logs "bogus bTerminalLink 2" and creates the MIDI port but
# no audio PCM; with UAC2 first the PCM appears and a captured WAV is bit-exact. (Likely cause:
# f_midi also exposes an Audio Control interface and the host takes the first one; not verified.)
ln -sf "$CFG/$GADGET/functions/uac2.usb0" "$CFG/$GADGET/configs/c.1/uac2.usb0"
ln -sf "$CFG/$GADGET/functions/midi.usb0" "$CFG/$GADGET/configs/c.1/midi.usb0"

echo "$UDC" > UDC
echo "ZERO-OS USB MIDI and 44.1 kHz stereo output bound to $UDC"
