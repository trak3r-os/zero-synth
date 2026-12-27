# Project map

Where each area stands. Evidence and dates are in [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md).

| Area | State |
| --- | --- |
| Core: parameters, Engine SDK, registry, voice manager, MIDI parser, presets, offline/WAV rendering | Done. 36 engines, 2132 factory presets, an effects rack on every engine, a patch randomizer. |
| Real-time audio on the Pi Zero | Done: ALSA direct, bounded buffer scheme, flush-to-zero for the VFP11, `SCHED_FIFO` audio thread. |
| Local panel | Done: 128×64 SSD1306 graphics, EC11 encoder; every parameter of every engine, random sounds, user presets, scope, settings. |
| USB integration | Two profiles: `audioface` (gadget) and `standalone` (Pi Zero as host, Tracker as device), switchable with `scripts/set-profile.sh`, with Tracker auto-detection and hot-plug reconnect. |
| TRACK3R LINK | Protocol (SysEx v2) and daemon-side snapshot/restore implemented, thread-safe across the render boundary (TSan-clean test) and on in the installed service (`--no-link` turns it off). |
| Tracker-side app (`zero_link.tmod`) | Written in [tracker/zero-link/](../tracker/zero-link/README.md): capture/restore/ping over LINK, builds and verifies with the TRACK3R-OS SDK (ABI 1.15, unmerged branch), host-tested against the real endpoint. Not run on a Tracker; driven on the Pi only through `zero-link-probe` (the app's protocol core, no Tracker). |
| Enclosure | STL files for tub, lid and knob in [hardware/enclosure/](../hardware/enclosure/). Fit checked on the computer only; not printed yet. |
| Further ideas | Multitimbral mode, tempo sync to MIDI clock, audio input, `.so` engine plugins, SD image releases. |
