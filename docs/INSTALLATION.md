# Installation

Two contexts: **development host** (Linux x86_64 / macOS) and **device**
(Raspberry Pi Zero, Raspberry Pi OS Lite 32-bit).

## Development host

Requirements: CMake ≥ 3.16, a C++17 compiler, git. Optional: `libasound2-dev`
(enables the real-time ALSA backends; without it the build uses the offline
backend only — this is by design and all tests still run).

```bash
git clone <this repo> zero-synth && cd zero-synth
scripts/build.sh
scripts/test.sh
scripts/render-demo.sh demo.wav 4 sine
```

## Raspberry Pi Zero (device)

1. Flash **Raspberry Pi OS Lite (32-bit)** to the microSD.
2. Boot once with UART console or SSH over USB (no Wi-Fi on Pi Zero) to
   enable SSH if desired: `sudo raspi-config` → Interface Options → SSH.
3. Copy this repository to the device (USB stick or `scp`).
4. Install dependencies: `sudo scripts/install-dependencies.sh`
   (installs build-essential, cmake, libasound2-dev, libgpiod-dev, i2c-tools).
5. Build: `scripts/build.sh`
6. Test: `scripts/test.sh`
7. Install the service, tools and factory presets with
   `sudo scripts/install.sh`. The service runs as `zero-os` and uses
   `/etc/zero-os/zero-os.env` for `ZERO_PCM`, `ZERO_ENGINE` and `ZERO_BLOCK` (audio
   period in frames, default 256); the USB
   profile comes from `/etc/zero-os/zero-os.conf`.
8. Choose the USB profile (both need a reboot afterwards):
   - **Audioface (default, `profile=audioface`)**: connect the Pi Zero and
     Tracker as USB peripherals to the Pi 5 Audioface. The ZERO-OS MIDI and
     UAC2 profile needs a free peripheral-mode USB controller. Set up that
     profile from a separate management connection before starting the
     service with its default UAC2 PCM. [USB gadget setup](USB_GADGET.md).
     `sudo scripts/set-profile.sh --apply audioface && sudo reboot`
   - **Standalone (`profile=standalone`)**: the Pi Zero is the USB host;
     plug the Tracker into the Pi's OTG **data** port (micro-USB) and power
     only the Pi. **Power delivery over that port is hardware-pending — read
     the warnings in [USB host mode](USB_HOST.md) first.**
     `sudo scripts/set-profile.sh --apply standalone && sudo reboot`
   `scripts/set-profile.sh` without `--apply` is a dry-run that prints the
   exact diff; it is idempotent and backs up `config.txt`/`cmdline.txt`.
   `scripts/diagnose.sh` shows the active profile, OTG role, attached USB
   devices, Tracker PCM/MIDI detection and under-voltage flags.
9. For a bench test over the Pi Zero's USB Ethernet management link,
   load `snd-aloop` and set `ZERO_PCM=hw:CARD=Loopback,DEV=0` in the
   environment file, and `ZERO_BLOCK=256` (Loopback does not run in real time
   with smaller periods). Capture from `hw:CARD=Loopback,DEV=1`. Switch the PCM
   back to the UAC2 device when testing audio return through Audioface.
10. For a connected OLED and encoder, run `sudo scripts/setup-hardware.sh`
    and follow the panel wiring instructions for the chosen revision.

11. **TRACK3R LINK is on** in the installed unit (the Tracker app `zero_link.tmod` stores and
    restores the sounding patch over SysEx; see [TRACK3R_INTEGRATION.md](TRACK3R_INTEGRATION.md#8-live-link-on-the-pi-zero)).
    To turn it off, add `--no-link` to the `ExecStart` of the unit (or of the `panel.conf` drop-in,
    which carries its own `ExecStart`); an install made before 2026-12-08 has `--no-link` there
    and must have it removed by hand (`sudo systemctl edit zero-os`, then restart).

Use `zero-os-daemon --offline` for a WAV smoke test. The installed service
requires ALSA and reports a startup error if its PCM cannot open. It starts
headless with live snapshot handling disabled pending the thread ownership
fixes recorded in [Development Status](DEVELOPMENT_STATUS.md).

## Cross-compiling for ARMv6

Use a real `arm-linux-gnueabihf` toolchain with ARMv6 baseline:

```bash
cmake -S . -B build-arm \
  -DCMAKE_TOOLCHAIN_FILE=cmake/armv6-rpi.cmake \
  -DCMAKE_BUILD_TYPE=Release
```

Verify the result is ARMv6 (not ARMv7+): `readelf -A build-arm/... | grep Tag_CPU_arch`
must show `v6` (or v6KZ), and `Tag_CPU_name` "ARM1176JZF-S"-compatible.
Any `arm-linux-gnueabihf` GCC defaults to ARMv6ZK hard-float on Raspbian —
confirm with `readelf`, do not assume.
