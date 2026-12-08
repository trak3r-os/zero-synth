# Project map

Where each area stands. Evidence and dates are in [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md).

| Area | State |
| --- | --- |
| Core: parameters, Engine SDK, registry, voice manager, MIDI parser, presets, offline/WAV rendering | Done. 19 engines, 62 factory presets. |
| Real-time audio on the Pi Zero | Done: ALSA direct, bounded buffer scheme, flush-to-zero for the VFP11, `SCHED_FIFO` audio thread. |
| Local panel | Done: 128×64 SSD1306 graphics, EC11 encoder menu, Settings (brightness, auto-dim, sleep, flip, encoder direction). |
| USB integration | Two profiles: `audioface` (gadget) and `standalone` (Pi Zero as host, Tracker as device), switchable with `scripts/set-profile.sh`, with Tracker auto-detection and hot-plug reconnect. |
| TRACK3R LINK | Protocol (SysEx v2) and daemon-side snapshot/restore implemented and tested. The installed service starts with `--no-link`. |
| Tracker-side app (`zero_link.tmod`) | Written in [tracker/zero-link/](../tracker/zero-link/README.md): capture/restore/ping over LINK, builds and verifies with the TRACK3R-OS SDK (ABI 1.15, unmerged branch), host-tested against the real endpoint. Not run on a Tracker; needs live LINK fixed and enabled in the daemon. |
| Enclosure | STL files for tub, lid and knob in [hardware/enclosure/](../hardware/enclosure/). |
| Further ideas | Multitimbral mode, effects, modulation matrix, audio input, `.so` engine plugins, SD image releases. |
