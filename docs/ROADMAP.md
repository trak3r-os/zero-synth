# Roadmap

- **Phase 0** — Research & feasibility: DONE (TRACK3R-OS inspected, USB/MIDI/audio facts verified in `docs/TRACK3R_INTEGRATION.md`).
- **Phase 1** — Core MVP: DONE (repo, CMake, params, engine SDK, registry, voice manager, SINE, offline+WAV, MIDI parser, presets, 36 tests, demo render).
- **Phase 2** — USB integration: PARTIAL (usb-diag tool + setup scripts done; UAC2 host capture/playback at 44.1 kHz and Tracker connection test pending on hardware).
- **Phase 3** — Physical UI: pending (OLED SSD1306, EC11 encoder, dynamic menus, simulator).
- **Phase 4** — Engines: virtual analog, FM (2/4-op), wavetable, chip, drums, physical.
- **Phase 5** — TRACK3R LINK: design done (`docs/TRACK3R_LINK_PROTOCOL.md`), implementation pending.
- **Phase 6** — Community engine ports (Plaits/Braids/DaisySP algorithms where licenses allow) + C ABI `.so` plugins.
- **Phase 7** — Advanced audio: multitimbral, effects, modulation matrix, audio input.
- **Phase 8** — Distribution: SD image, releases, checksums, recovery.
