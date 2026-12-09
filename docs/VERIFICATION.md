# Verification

What has been checked, on what, and what has not. The README only summarises this. Every row names the machine it ran
on; a host (simulator) result is never a hardware result. Dated evidence, commands and open issues are in
[DEVELOPMENT_STATUS](DEVELOPMENT_STATUS.md); how to run the suites is in [TESTING](TESTING.md).

## Results

| Check | Result | Where |
| --- | --- | --- |
| Release build and test suite | 36 suites, 287 cases pass (2026-12-09) | Linux x86_64 |
| ASan + UBSan build and test suite | 287 cases pass, no ASan/UBSan reports (2026-12-09) | Linux x86_64 |
| Native ARMv6 build, installed with `scripts/install.sh` | `v6KZ` / `VFPv2` binary, no ARMv8 instructions; audio thread `SCHED_FIFO` 20; the panel and settings tests pass on the board | Pi Zero Rev 1.3 |
| systemd service, MIDI → engine → ALSA audio | A note sent through ALSA seq was captured from the ALSA Loopback (peak 11450/32767, no full-scale samples) | Pi Zero Rev 1.3 |
| Daemon and unit tests built natively on the board (ALSA on), telemetry and panel tests included | 270 passed, 0 failed (no CMake or ALSA dev package on the board: generated Makefile, see the status doc) | Pi Zero Rev 1.3 |
| MIDI-to-sound latency over the real USB audio path (UAC2 gadget, host-side clock, `sine`) | About 30 ms at 256 frames, 17 ms at 128, 10 ms at 64 (2, 2 and 1 runs); no missed notes. ALSA Loopback is not a valid bench for this | Pi Zero Rev 1.3 + Linux host |
| 8-note chord, 20 s, USB audio path | `plaits` clean at 128 and 64; `chorus_poly` clean at 64 with 2-13 % margin on its slowest block, xruns at 128 and in one of two runs at 256 | Pi Zero Rev 1.3 |
| Service on the UAC2 gadget: reopen when the host is not capturing, automatic `f_midi` wiring | Same process, 0 restarts, resumes playing when the host captures; USB MIDI notes reached the engine and came back as audio (peaks 0.12-0.14) | Pi Zero Rev 1.3 + Linux host |
| Persistent USB AUDIO mode (`usb_mode=audio`) and the way back | Applied through the `zero-usb-mode` units and **kept after a power cycle** (checked from the host: AUDIO mode has no SSH); switching back with the OLED (Settings > USB MODE > ETHERNET) restored SSH | Pi Zero Rev 1.3 + Linux host |
| Daemon CPU on the bench (`chorus_poly`, after notes) | Audio thread 8 % user, 0 % system (82-87 % system before the flush-to-zero fix) | Pi Zero Rev 1.3 |
| OLED and encoder | Display and encoder navigation confirmed working on the bench unit by its owner | Pi Zero Rev 1.3 |
| Standalone profile, discovery and reconnect | Unit-tested against fixtures of `/proc/asound`, sysfs and a boot config; the profile script is tested in dry-run, apply and idempotency | Host |

| Panel: macro value kept after a push, Preset screen previews on turn | Host test (`Panel.ConfirmedMacroValueSurvivesTheAsyncCommandPath`, `Panel.PresetTurnPreviewsAfterTheKnobRestsPushKeepsAndGoesHome`). The daemon was rebuilt on the board and the service restarted with it (same binary hash); the owner then confirmed on the OLED and encoder that both fixes work (owner report, not a command run in the session) | Host; Pi Zero Rev 1.3 |

## Not covered

Not covered by a physical test in this repository: the `CPU` readout on the OLED, macOS and Windows hosts, a boot without the USB host connected, a Tracker attached to the Pi Zero (either profile), the I2S DAC
and MIDI DIN options, the enclosure fit, and the `zero_link.tmod` app on a Tracker (it builds and passes host tests only). The dated evidence and the
open issues are in [DEVELOPMENT_STATUS](docs/DEVELOPMENT_STATUS.md).
