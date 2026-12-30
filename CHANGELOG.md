# Changelog

## Unreleased — enclosure that fits, hardware notes corrected, 2026-12-27

- **New enclosure files** in `hardware/enclosure/`. The USB and HDMI openings line up with the connectors, the lid
  screws hold in the plastic, the neck of the encoder fits through the lid and the knob grips a D shaft. All three lie
  on the bed the right way round. Checked on the computer, not printed yet.
- `scripts/setup-hardware.sh` printed the encoder pins of an early proposal. It prints GPIO4/14/17 now, as in
  `docs/PINOUT.md`, and points to `scripts/free-uart.sh`.
- `docs/HARDWARE.md` no longer lists the SH1106: there is no driver for it.
- The pins of the optional I2S DAC were wrong in `docs/PINOUT.md` and `docs/HARDWARE.md`: DIN goes to GPIO21, not
  GPIO20, and SCK goes to GND. `scripts/setup-hardware.sh` prints the same pins. `docs/PINOUT.md` also
  explains how to enable the DAC. Not tested with a DAC yet.

## Unreleased — 36 engines, 2132 presets, effects, randomizer, new panel, 2026-12-26

Designed and checked by measurement; nobody has listened to the new engines or presets yet. Evidence:
`docs/DEVELOPMENT_STATUS.md`.

- **17 new engines.** Synths: `viper` (dual-filter virtual analog), `hypersaw`, `oracle` (five-voice poly mod), `jove`
  (twin VCO), `acid`, `soline` (string machine), `mutant` (20 oscillator models), `wavescan` (wavetables), `beatbox`
  (8 kits). Simulators, a new family: `motor`, `rotor`, `dubsiren`, `gizmo`, `critter`, `elements`, `tract`, `brown`.
- **All 19 existing engines rebuilt or extended**: anti-aliased oscillators, oversampled filters where they
  distort, many new parameters. Ids and ranges of the old parameters were kept, the sound was not always:
  - `chorus_poly` is 13-20 dB louder than before with old songs; check the mixer level.
  - `ladder_mono`, `gfunk`, `fm`, `fm6`, `westcoast` and `drum` sound different with old patches. `westcoast` plays
    chords unless `MODE` is mono.
  - The six Felucca ports changed slightly, `noise` the most. `physical` and `plaits` keep their parameter laws, not
    their exact sound.
- **2132 factory presets (203 before)** in 16 categories. Every preset is checked for level, DC, clipping, hanging
  notes and near-duplicates. Measured on a Pi Zero at full polyphony, the
  heaviest takes 58 % of it and half of them less than 30 %.
- **Effects rack on every engine**: drive, bass, chorus, phaser, delay, reverb (parameter ids 101..109). Off unless a
  preset uses it; the whole rack costs about 13 to 16 % of the Pi Zero.
- **Randomizer for every engine** (`src/core/patch_randomizer.h`): new sound, mutation, wild, or one section. It plays
  each candidate silently, rejects the silent, broken or too expensive ones and sets the volume.
- **`docs/ENGINES.md`**, generated from the code by the new `zero-engine-catalog`. More new tools:
  `zero-engine-bench` (load on the Pi), `zero-random-patch`.
- **Fixes**
  - Values that arrive together with the first note count from its first sample. They used to slide in over about
    20 ms, so the first note after a preset change could start with the old pitch, cutoff or glide.
  - `fm6` operator ratios of 4x and above are exact now (they played lower than labelled).
  - Three presets were filed under `gfunk` but belonged to `fm` and `digital`; they moved to their engines.
  - Applying a preset on the audio thread searches the parameters of an engine much faster.
- `physical` and `drum` no longer use vendored DSP; `third_party/phys-dsp` and `third_party/daisysp` left the build.
- **New panel.** Every screen was redrawn for the 128x64 OLED, with own fonts in four sizes, icons, and animations
  that never delay an input. It runs on the bench unit; what is still to be judged there is listed in `docs/PANEL.md`.
  - **Home**: live scope (line, fill, mirror, spectrum, XY; hold to change), level with peak hold, voices, and a macro
    appears for a moment when a controller moves it.
  - **Engine**: a card per engine with its own emblem, grouped by family. **Preset**: grouped by category; a fast turn
    jumps from group to group.
  - **Sound** (new): every parameter of every engine, in pages with envelope, filter, waveform and FM algorithm drawings.
  - **Random** (new): rolls new sounds, mutations or single sections, with eight steps of undo; a double push rolls the
    open SOUND page.
  - **Save** (new): user presets `USER 01` to `USER 99` per engine in `$STATE_DIRECTORY/presets`.
  - **Settings**: new rows `SCOPE` and `SAVER` (screensaver while dimmed). Existing `panel.conf` files keep loading.
  - Only the changed parts of a frame go over I2C, a bus error is followed by a full repaint, and a still screen sends
    nothing. At most 1.2 % of the Pi Zero's CPU for drawing (measured; the I2C driver's share was not).
- **The encoder follows kernel edge events** instead of sampling the pins every millisecond. On the Pi Zero the reader
  needs 0.05 % of the CPU at rest (7.5 % before) and no longer loses steps on a fast turn (40 of 40 detents at 0.8 ms
  per edge, 26 of 40 before). Kernels without line events fall back to sampling.
- **Panel and audio thread no longer share the engine.** Edits, parsed presets, parameter values and scope samples cross
  over lock-free, bounded paths (`src/app/panel_channel.h`). Fixes: presets were parsed (with allocations) on the audio
  thread; the last value of a fast turn could be lost when the queue was full; panel edits were rounded to 7-bit
  controller steps; the MIDI lamp and `RESET COUNTERS` were never connected in the daemon.
- **Presets may carry a `category`** (`docs/PRESET_FORMAT.md`). Optional; the format version stays 1.
- **New tools and options**: `zero-ui-bench` (cost of the panel), `zero-panel-sim --picture` (the OLED picture in a
  terminal, in real time), `zero-oled-shot --sheet FILE` (all screens in one picture), `--cards FILE` (the card of every
  engine) and `--movie DIR` (an animated tour, frame by frame).

## Unreleased — CPU readout, `--block`, UAC2 service, 2026-12-09

- **141 new factory presets (62 -> 203), every engine covered.** New files only, no existing preset changed.
  `presets/gfunk/` gains the portamento lead family (Worm Lead, Fat Worm, Hollow Worm, Lazy Slide, Nasal Whine,
  Sunset Whistle) plus Sub Slide, Saw Thump, Tri Pocket and Clav Poke; `presets/ladder_mono/` gets a ladder take on the
  same lead (Worm Whine). `sine` gets its first bank (`presets/sine/`, 6 patches). Per engine: sine 6, westcoast 6,
  fm 8, digital 7, gfunk 10, chorus_poly 7, ladder_mono 7, layered_pcm 7, padsynth 6, analog 8, phase 7, lofi 9,
  trio 8, noise 7, wheel 9, fm6 9, physical 6, plaits 8, drum 6. Every file lists the engine's full parameter set, so
  loading one never inherits values from the previous patch. Voiced from the DSP code and offline level/spectrum
  measurements on the host; not auditioned by ear and not rendered on the Pi (see `docs/DEVELOPMENT_STATUS.md`).

- **Panel: Preset screen previews on encoder turn.** The highlighted preset loads once the knob has rested ~100 ms
  (one load per spin, not one per detent); push keeps it and goes Home; long push goes Home and reloads the preset that
  was loaded on entry. The cursor starts on the loaded preset. Confirmed working on the bench board by its owner.
- **Panel fix: a macro value confirmed with a push no longer snaps back to the old value.** With the daemon's command
  path the engine only receives the edit a block later, but the screen was redrawn at once from the engine's old value.
  The model now shows the confirmed value until the engine reports it (or ~1 s passes without it). The daemon also rounds
  the value to the nearest CC step instead of truncating it. Confirmed working on the bench board by its owner.

- **OLED Home shows `CPU nn%`**: the audio thread's DSP load (render time per period, about 250 ms windows),
  published through a lock-free `AudioTelemetryChannel` and `TelemetryBridge`; `CPU --` when the reading is stale.
  Not whole-system CPU.
- **Settings > PERIOD** on the panel (64 / 128 / 256 / 512 frames, shown as frames/ms), saved as `block=` in the
  settings file. Confirming it makes the daemon end the audio session and reopen the device with the new period
  without restarting the process; the saved value wins over `--block` / `ZERO_BLOCK` at start.
- **`zero-os-daemon --block N`** (32..2048 frames, default 256); the stop line now prints `worst_block_ms` and
  `budget_ms`. `systemd/zero-os.service` reads `ZERO_BLOCK` (default 256).
- **Audioface profile: the daemon no longer exits when the PCM cannot be opened or the USB host is not capturing**; it
  reopens with backoff (1 s up to 10 s) and keeps the panel running. It also connects the gadget's `f_midi`
  sequencer port to its own MIDI port by itself (both ways, re-checked every 2 s).
- **`tools/latency_probe.cpp` and `scripts/latency-bench.sh`** (MIDI-to-sound latency and xruns; the probe can run on a
  host against the board's USB MIDI/audio with `--warmup`).
- Measured on a real Pi Zero, UAC2 path: about 30 / 17 / 10 ms at 256 / 128 / 64 frames; `chorus_poly` with an 8-note
  chord does not keep up at 128 (see `docs/PERFORMANCE.md`). The ALSA Loopback is not a valid latency bench.
- The persistent USB AUDIO mode was applied to the bench board, survived a power cycle (host-side checks only) and was
  switched back to ETHERNET from the OLED, which restored SSH.

## USB mode switch, UAC2 on hardware, 2026-12-09

- **Settings > USB MODE** (ETHERNET / AUDIO) on the panel, persisted as `usb_mode=` in the panel
  settings file; applied by a root-side `zero-usb-mode.path` + `.service` running the new
  `scripts/usb-mode.sh` (idempotent, runtime-only, rollback to `g_ether` on failure, no-op in the
  `standalone` profile). Default stays ETHERNET. AUDIO has no Ethernet.
- **Fixed `scripts/setup-usb-gadget.sh`**: UAC2 is now linked before MIDI. With MIDI first a Linux host
  got the MIDI port but no audio PCM (`bogus bTerminalLink`).
- **Fixed `scripts/uac2-bench.sh`**: unset `g_ether` MACs read back as `(null)` and aborted the switch;
  now only real MACs are used, a failed switch rolls back to `g_ether`, output goes to the journal,
  and `check` builds the gadget without binding it.
- UAC2 audio captured on a real Pi Zero: 14/14 WAVs bit-exact over the bench gadget.

## Engine hardening from a per-engine stress sweep, 2026-12-08

New `EngineStress` suite (every engine, every factory preset), built under ASan+UBSan, and the
`zero-engine-check` tool. Fixed what they found:

- **Plaits**: heap overflow when the host block (or `maxBlockSize`) was smaller than the 12-sample
  quantum, and samples dropped at every `process()` call whose size was not a multiple of 12
  (the partial quantum is now kept between calls).
- **ladder_mono**: output went NaN at high cutoff + high resonance (linear feedback loop unstable);
  feedback is now saturated, so the ladder is bounded.
- **ParameterSet**: a NaN parameter value stuck in the engine (`std::clamp` passes NaN) and poisoned
  smoothers/filters until reset; NaN is now ignored, infinities clamp.
- **westcoast**: released voice slots were never freed (voice count stuck at 1, full DSP running
  forever after the first note).
- **physical**: a voice never reaped (fixed-point rounding-noise floor above the -84 dBFS reaper
  threshold) kept the engine busy forever after one note; threshold raised to about -72 dBFS output.
- **gfunk**: `activeVoiceCount()` reported 0 while the release tail was still audible.
- **physical, fm6**: `initialize()` called twice leaked the previous DSP instance.
- **chorus_poly**: DC offset (-0.11 / -0.05) on the default patch (5 % pulse at PWM 0), now removed
  by subtracting the pulse mean. **digital** (wavetable model): wavefolder DC (0.10 on
  `pad_espectral`), now blocked with a 10 Hz high-pass.
- **chorus_poly, layered_pcm, padsynth**: survivors got a sudden gain step whenever another voice
  ended (instant 0.9/count); gain now falls instantly but rises over ~200 ms (`core/voice_gain.h`).
- **Felucca (vendored)**: two undefined behaviours found by UBSan: signed 32-bit overflow in
  `mulq15` (NOISE pink/brown) and a negative shift in `pitch_inc` (TRIO). Both patched, documented
  in THIRD_PARTY.md, generator updated to match.
- Engines' `info()` sample-rate range now has to agree with what `initialize()` accepts (tested).
- New bench tooling for recording the UAC2 USB audio on a computer: `scripts/uac2-bench.sh` (Pi side,
  keeps USB Ethernet/SSH alive, auto-revert), `scripts/uac2-capture.sh` and `tools/uac2_compare.py`
  (host side). Not yet run against the real gadget: it needs a root step on the Pi.

## Unreleased — live LINK made safe and enabled, 2026-12-08

- The installed unit no longer passes `--no-link`. Fixed first: engine swap left the ALSA backend
  rendering a freed engine (`AlsaAudioBackend::setEngine`); `LinkSession` is now a lock-free
  handoff (staged restore and snapshot reads cross threads by atomics, the audio thread never
  allocates or frees; ThreadSanitizer-clean test); the panel adopts a swapped engine on its own
  thread (`PanelModel::postEngine`); snapshots with more than 127 parameters are refused, not cut.
- **LINK replies now actually leave the daemon** over ALSA: the SysEx event lacked the variable-length
  flag and was rejected silently. Failures are counted and logged.
- Restoring the same patch a second time was ACKed but never applied (the duplicate check never expired); it now only applies to a retry within 4 s.
- New tool `zero-link-probe`: drives a running daemon with the Tracker app's own protocol core.

## Unreleased — `zero_link.tmod`, LINK frames capped at 192 bytes, 2026-12-08

- **New Tracker app** in `tracker/zero-link/` (capture / restore / ping over TRACK3R LINK, project
  blob with magic, version and CRC-32; F4 chooses USB / DIN / both). Freestanding core `zl_core.h`
  plus SDK glue `zero_link.cpp`; `build.sh` runs the SDK generator, packer and `verify`.
  Host-tested against the real LINK endpoint; **not run on a Tracker**.
- **ZERO-OS now emits LINK frames of at most 192 payload bytes** (`kTxPayloadBytes`; the decoder
  still accepts 256) because TRACK3R-OS drops 255+ byte SysEx on USB-in. Fragment counts in tests
  and the protocol doc follow.
- Tests: `ZeroLinkCore` (13) in the normal suite; `ZeroLinkApp` (5) when configured with
  `-DZERO_O3M_SDK_DIR=<TRACK3R-OS checkout>`.

## Unreleased — encoder fix, menu navigation and Settings screen, 2026-12-08

- **Encoder fixed (root cause: GPIO ABI mismatch).** Lines were requested with the
  v2 ABI but read with the v1 ioctl (a macro name that does not exist), so every
  read failed with `EINVAL` and no edge was ever seen; found with `strace`. Both
  now use one switch, startup verifies a read, failures are logged. Also: `GpioPanelInput` fed the raw active-low KEY level to the
  debouncer as "pressed" (inverted push); rotation emitted Up/Down, which on
  Home jumped between screens. Rotation is now `PanelAction::Next`/`Prev`
  (clockwise = Next), the GPIO line request happens in `start()` so a failure
  is reported instead of leaving a silent "running" panel, and the decoder
  syncs to the knob's resting detent. Edges captured from the real knob are a
  unit test.
- **Home is a menu.** Rotate to highlight Engine / Preset / Macros / Perf /
  Settings, push to enter, long push to go back. The five-button layout still
  works (Up/Down move the highlight).
- **Settings screen** (new `src/ui/panel_settings.*`): brightness, auto-dim
  after N minutes, dim level, sleep (minimum brightness, never off) after N minutes, flip 180 degrees,
  encoder direction. Applied live, saved on confirm to `panel.conf` in the
  service state directory (atomic write). Any input restores full brightness.
- `Ssd1306Display`: contrast, display on/off and flip commands.
- Tests: Panel (menu, rotation-while-editing, settings edit/commit/cancel,
  reverse encoder) and PanelHw (captured edges, step table, settings file,
  idle timer, display controls, worker dim/off/wake, persistence).

## Unreleased — standalone profile (Pi Zero as USB host), 2026-12-08

- **Two OTG profiles**: `audioface` (Pi Zero as USB gadget, unchanged default)
  and `standalone` (Pi Zero as USB host; Polyend Tracker TRACK3R-OS as
  UAC2+USB-MIDI device at 44.1 kHz). Config in `config/zero-os.conf`
  (`profile`, `tracker_pcm`, `tracker_midi`, `tracker_vid`/`tracker_pid`),
  installed to `/etc/zero-os/zero-os.conf`; the daemon reads it via
  `--config` (systemd unit updated; still no network/Audioface dependencies).
- New `scripts/set-profile.sh`: idempotent profile switch with `--dry-run`
  (prints the exact diff), `--apply` (timestamped backups of
  `/boot/firmware/config.txt` + `cmdline.txt`, touches only the marked
  `dtoverlay=dwc2,dr_mode=…` block and the `profile=` line), reboot notice.
- New `src/usb/tracker_discovery.*`: Tracker ALSA PCM + sequencer MIDI port
  detection by stable identity (card id/name, sysfs USB VID:PID cross-check;
  PCM name `hw:<card-id>,0`, never card index), root-prefixed for tests.
- New `src/usb/reconnect.h`: hot-plug reconnect state machine — exponential
  backoff 1 s→30 s, counted/reported attempts, all-notes-off latched on
  disconnect; driven from the daemon control thread only.
- Daemon: `--profile`/`--config`; standalone mode auto-detects the Tracker,
  connects Tracker→ZERO-OS and ZERO-OS→Tracker sequencer ports
  (`snd_seq_connect_from/to`, new in `AlsaMidiBackend`), streams stereo
  44.1 kHz S16_LE to the Tracker UAC2 playback ("USB RETURN"), retries with
  backoff when the Tracker is absent, resets the engine on disconnect, clean
  SIGINT/SIGTERM stop. Audioface path unchanged.
- `zero-usb-diag` / `scripts/diagnose.sh`: active profile, OTG role, dwc2
  dr_mode, attached USB devices with VID:PID, Tracker PCM/MIDI detection,
  under-voltage flags (`vcgencmd get_throttled` / dmesg), read-only.
- Tests: suites `TrackerDiscovery` (fixture `/proc/asound/cards`,
  `/proc/asound/seq/clients`, sysfs-like tree), `Reconnect`, `AppConfig`,
  `suite_set_profile` (dry-run diff, apply, idempotency, backups against a
  temp `config.txt`). 31/31 CTest on Linux x86_64 in both the non-ALSA build
  and an ALSA build (staged libasound headers + system `libasound.so.2`).
  Standalone daemon smoke-run on the host: backoff retries when no Tracker is
  present (1 s/2 s/4 s, counted, clean stop), session on `null` PCM in both
  profiles. **Nothing run on a Pi Zero; Pi OTG VBUS power and Tracker
  device-port power remain hardware-pending** (docs/USB_HOST.md).
- Automatic (ID-pin, no-reboot) role switching investigated and **not
  implemented**: cannot be shown from the available config (no overlays in
  repo, no dwc2 on the dev host); documented as hardware-pending in
  docs/USB_HOST.md.

## Unreleased — Pi service verification, ALSA buffer bounds, OLED glyphs (2026-12-08)

- ALSA backend: bounded four-period buffer (was the driver's maximum, Loopback
  262144 frames), underruns no longer stop the stream (silence fill, counted),
  error pause + limit instead of a prepare loop, best-effort SCHED_FIFO
  (`LimitRTPRIO=20` in zero-os.service). Buffer size verified on the board with
  a probe; SCHED_FIFO and the hot-thread defect are not; see
  docs/DEVELOPMENT_STATUS.md.
- Vendored DaisySP `Utility/dsp.h`: `vmaxnm`/`vminnm` asm limited to Cortex-M7 and
  ARMv8 (it broke the ARMv6 build and would fault on the Pi Zero).
- Audio thread: flush-to-zero (`core/fp_mode.h`). Fixes the 82-87 % system CPU /
  xrun storm caused by denormals on the Pi Zero's VFP11 after a note.
- OLED font: add `[`, `]`, `^`, `_` (ASCII 32..95); macro bar shortened to fit
  the 16-column grid. New test `PanelHw.PanelPunctuationHasOwnGlyphs`.
- Graphical OLED view (`drawPanel`) with header band, pips, meters and sliders;
  new `Ssd1306Display` primitives; PANEL.md updated. 205 unit cases.
- New tool `zero-oled-shot` and README screenshots (simulator renders).
- README rewritten with badges, Tracker integration status and verification
  table; GitHub Actions CI (Release + ASan/UBSan, ALSA backends on), triggered only
  by a published release.

## Unreleased — Plaits models + DaisySP drum kit (2026-12-08)

- New engine `plaits` (models STRING / MODAL / PARTICLE) per
  docs/FM1_ENGINE_EXPANSION_HANDOFF.md §2: vendored the MIT Plaits DSP subset
  from pichenettes/eurorack @ `f4cfa769` (+ stmlib @ `e3bd7c9`) into
  `third_party/plaits/`; upstream `voice.cc` not used — our original adapter
  `src/engines/plaits_engine.{h,cpp}` drives the model engines directly with
  12-sample block buffering, per-voice arenas, 6 voices, 44.1 kHz, parameter
  ids base 0x30000, macros 21..24 alias TIMBRE/MORPH/HARMONICS/DECAY.
  Vendored `dsp.h` switched to 44.1 kHz (attributed); only the two needed LUTs
  extracted from resources.cc; built with -DTEST (portable stmlib host path).
  3 presets in `presets/plaits/` (String Pluck, Modal Bell, Particle Cloud).
- New engine `drum` (DaisySP MIT analog bass/snare/hi-hat) per the same
  handoff: `third_party/daisysp/` + original `src/engines/drum_engine.{h,cpp}`;
  note-mapped kit, 6 voices, 8..96 kHz, ids base 0x40000, macros 21..24 alias
  TUNE/TONE/DECAY/ACCENT, voices reaped below -54 dBFS. 3 presets in
  `presets/drum/` (Punchy Kit, Deep Kick, Tight Hat).
- AMB-1 auditioned and documented as not ported (generative API, MPL-2.0);
  see THIRD_PARTY.md.
- 14 new tests (suites `Plaits`, `Drum`). 202/202 unit cases, 27/27 ctest
  (Release and strict ASan/UBSan).

## Unreleased — PHYSICAL engine (modal/membrane/string, MIT DaisySP port) (2026-12-08)

- New engine `physical` per docs/FM1_NEXT_PORTS_HANDOFF.md §3: vendored the
  MIT `phys_dsp.c` (DaisySP resonator/string fixed-point port) from
  hugelton/Felucca @ `a099e112` into `third_party/phys-dsp/`; the GPL-3.0-only
  `eng_phys.c` glue was NOT vendored. The file is self-contained (no external
  tables needed).
- Original bridge `src/engines/physical/phys_bridge.c` + engine
  `src/engines/physical_engine.{h,cpp}`: three models (MODAL bar/tine, MEMB
  membrane, STRING), 6 voices, 44.1 kHz, 32-sample blocks buffered for
  arbitrary caller sizes, instance-local per-voice state (preparable
  off-thread), voices reaped below -84 dBFS. Parameter ids base 0x20000;
  macros 21..24 alias BRIGHTNESS/DECAY/STRUCTURE/STRIKE. DECAY is inverted
  against the DSP's Q parameter so DECAY 1 = fast decay.
- 3 original factory presets in `presets/physical/` (Modal Tine, Kalimba,
  Bright Mallet).
- 10 new tests (suite `Physical`): models sound, pitch octave ratio,
  strike-to-silence + reaping, velocity timbre, decay extremes, retrigger,
  panic, instance isolation, block-size independence, bounded chord, macro
  aliases, presets. 187/187 unit cases, 25/25 ctest (Release + ASan/UBSan).

## Unreleased — FM6 engine (six-operator FM, Apache-2.0 core) (2026-12-08)

- New engine `fm6` per docs/FM1_NEXT_PORTS_HANDOFF.md §2: vendored the
  Apache-2.0 `fm6_core.c` (msfa C port) from hugelton/Felucca @
  `a099e112` into `third_party/fm6-core/` (GPL-3.0-only glue and generator
  deliberately NOT vendored). Start-up tables come from our original MIT
  generator `tools/gen_fm6_tables.py` (msfa formulas at 44.1 kHz, CTL 32);
  the SINE table is the already-vendored MIT Felucca-Engines one.
- Original bridge `src/engines/fm6/fm6_bridge.c` (instance-local notes/LFO,
  32-frame quantum buffering, no allocation in render) and C++17 engine
  `src/engines/fm6_engine.{h,cpp}`: 6 voices, 44.1 kHz only, 60 descriptors
  with stable ids at base 0x10000 (> 65535, exercising the 32-bit LINK
  ParameterId), macros 21..24 aliasing OP1 RATIO/LEVEL, FEEDBACK, LFO DEPTH.
- 3 original factory presets in `presets/fm6/` (Electric Piano, Inharmonic
  Bell, Percussive Bass), all carriers algorithm 32.
- 11 new tests (suite `Fm6`): A440, +2 st bend, release to silence, CC64
  sustain, panic, two-instance independence, block-size independence,
  bounded max chord, macro alias sync, preset load+render.
  172/172 unit cases, 24/24 ctest suites (Release and strict ASan/UBSan).

## Unreleased — TRACK3R LINK wire format v2 (2026-12-08)

- Fixed the LINK framing bug from docs/TRACK3R_LIVE_EDITOR_HANDOFF.md step 1:
  the v1 last-fragment flag lived in bit 7 of the seq byte, which MIDI SysEx
  forbids (data bytes are 7-bit), so single-frame messages decoded in
  `LinkDecoder` directly but were lost through the production `MidiParser`.
  Wire format is now versioned **v2**: every frame byte is 7-bit; the seq
  byte carries the last-fragment flag in bit 6 and the fragment index in
  bits 0–5; bit 7 is reserved and rejected. Transport limits: ≤256 payload
  bytes/frame, ≤64 frames/transfer, ≤4096 bytes reassembled. `LinkDecoder`
  now validates every frame byte and fragment order (out-of-order or
  repeated fragments abort the transfer). Snapshot schema stays v1,
  independent of the wire version.
- 4 new `Track3rLink` cases (18 total): MidiParser→LinkDecoder byte path for
  single-frame and fragmented transfers with interleaved clock bytes,
  out-of-order fragment drop, fragment-count/reassembly bounds.
  161/161 unit cases pass (Release and strict ASan/UBSan).

## 0.5.0 — Original synth engines: CHORUS POLY, LADDER MONO, LAYERED PCM, SPECTRAL PAD (2026-12-08)

- Four original engines (no third-party DSP) per
  docs/SYNTH_AND_INSTRUMENT_ENGINES_HANDOFF.md §1–4, all registered in the
  EngineRegistry, daemon, renderer and panel:
  - `chorus_poly` — 6-voice Juno-style poly: band-limited saw + PWM pulse +
    sub per voice, amp + filter ADSR into a resonant SVF, equal-power pan,
    stereo chorus (two LFO-modulated delay taps + high-passed wet path,
    centered dry at CHORUS 0). Macros 21..24 = CUTOFF/PWM/CHORUS/RELEASE.
  - `ladder_mono` — Moog-style mono: 2 oscs (+ detuned third), sub, glide
    with continuous phase, last-note priority stack, driven 4-pole ladder
    low-pass with filter contour and keyboard tracking. CC 1 vibrato.
    Macros 21..24 = CUTOFF/RESO/DRIVE/GLIDE.
  - `layered_pcm` — 6 voices x 2 enveloped tones; 8 original additive loop
    tables generated at initialize (strings, vowels, bell, mallet, synth
    pulse, air); per-tone pitch/filter/gain/pan plus key and velocity ranges
    with soft fades. Macros 21..24 = BALANCE/BRIGHT/ATTACK/RELEASE.
  - `padsynth` — 4-voice spectral pads: two seeded band-limited loop tables
    per patch (PADsynth-style inverse DFT, splitmix32 seeds), live morph
    between them, per-channel detuned readers for stereo spread. Tables are
    rebuilt on seed/rolloff changes (control thread only). Macros 21..24 =
    MORPH/BRIGHT/SPREAD/RELEASE.
- 16 original factory patches (4 per engine) in presets/{chorus_poly,
  ladder_mono,layered_pcm,padsynth}/; scripts/render-synth-demo.sh →
  samples/synth/ (50 WAVs incl. velocity/macro sweeps and a legato lead,
  worst peak 0.693, 0 rail samples).
- 11 new tests (suite_synthengines): registration, render+release, block-size
  independence, CC 21..24 on all four, chorus correlation/fold-down, glide +
  last-note priority, ladder worst-case bounds, tone key/velocity ranges,
  padsynth seeded determinism + morph, A4 pitch, voice cap + panic, bank
  renders with engine-id validation.
- 157/157 unit cases, 23/23 ctest suites (Release and strict ASan/UBSan).

## 0.4.1 — FM-1 engine expansion: LOFI + TRIO + NOISE + WHEEL (2026-12-08)

- Vendored the remaining four Felucca-Engines cores @ 9a304aac (MIT);
  upstream 122/122 golden renders reproduced before vendoring. WHEEL's
  file-scope drawbar/rotor state moved into each instance's track_t via an
  attributed adaptation (eng_wheel_state.h), verified bit-identical to the
  upstream golden wheel renders.
- Bridge hosts all six engines in one TU and wires the upstream amp hook
  (LOFI stepped envelope); upstream labels/enum names exposed to panel and
  presets. Registered as `lofi`, `trio`, `noise`, `wheel` with per-engine
  CC 21..24 macros.
- 9 new tests (suite_felucca_six) incl. instance isolation, quantum
  equivalence, NOISE seeded determinism, WHEEL percussion single-trigger,
  LOFI stepped-envelope decay, zero-rail chords, 10-patch bank renders.
- OLED engine/preset list viewport now scrolls (6-row window keeps the
  cursor visible) with ^/v indicators; panel test added.
- 10 original presets in presets/{lofi,trio,noise,wheel}/;
  render-ports-demo.sh now renders all 15 port patches (45 WAVs, worst peak
  0.887, 0 rails). 146/146 unit cases, 22/22 ctest (Release + ASan/UBSan).

## 0.4.0 — FM-1 engine ports: ANALOG + PHASE (2026-12-08)

- Vendored Felucca-Engines @ 9a304aac (MIT) into `third_party/felucca-engines/`
  with license + provenance in THIRD_PARTY.md; upstream 122/122 golden renders
  and ASan/UBSan reproduced before vendoring.
- New `analog` and `phase` engines: C99 bridge over the vendored cores
  (instance-local state, 32-frame quantum with arbitrary-block buffering,
  per-chunk voice-count gain normalization) + C++17 SynthEngine adapter.
  44.1 kHz only (vendored tables); sample-identical output across block
  sizes 32..256 incl. non-multiples; zero rail samples at max 8-voice chord.
- 12 new tests (suite_felucca): instance isolation, block boundaries, A440,
  bend endpoints, velocity, release, panic, CC 21..24 macros, preset
  round-trip + engine-id validation, factory bank renders. Bridge passes a
  strict ASan+UBSan probe.
- Original presets: presets/analog (Warm Stab, PWM Brass, Sync Bass),
  presets/phase (Glass Keys, Moving Lead, Metal Stab);
  scripts/render-ports-demo.sh → samples/ports/ (peaks ≤ 0.65, no clips).
- 115/115 unit cases, 20/20 ctest suites (Release and ASan builds).

## 0.3.0 — G-funk pass (2026-12-08)

- New `gfunk` engine: monophonic voice with portamento (continuous phase
  through legato), last-note priority, delayed vibrato, sub-octave, resonant
  low-pass; macros 21..24 = GLIDE/VIBRATO/BRIGHT/RELEASE; tanh-bounded output.
- Six G-funk patches in `presets/gfunk/` (Glide Whistle, Cruise Bass, Rubber
  Bass, Electric Keys, Vowel Hook, Soft Chord Stab); `scripts/render-gfunk-demo.sh`
  renders the bank and a combined lead+bass groove (`zero-mix-wav`, new).
- `westcoast` display name is now COMPLEX OSCILLATOR (engine id unchanged).
- OnePoleSmoother::reset sets value and target (patch loads start settled).
- FM: per-voice feedback history, per-sample (block-independent) macro
  smoothing, per-voice gain 0.22, new SUSTAIN parameter (id 16).
- Digital: declared mono; formants are real SVF band-pass resonators with
  bounded gain; DECAY applies on next trigger (documented + tested).
- SINE: per-voice gain 1/8 (max chord below full scale).
- Rail regression: zero samples at 16-bit rails on max-chord renders, all engines.
- Daemon: audible offline smoke (events scheduled after engine init), preset
  engine-id validation before applying numeric ids, `--pcm` option,
  recoverable ALSA open (retry + backoff), bounded lock-free MIDI queue
  applied at block boundaries, panic on unrecoverable device error.
- USB gadget script adds the UAC2 function (f_uac2, stereo 44.1 kHz S16_LE)
  to the composite gadget; installer ships `zero-os-daemon` + presets;
  systemd unit runs the daemon with configurable PCM.
- Tests: 102/102 unit cases, 19/19 ctest suites (Release and ASan builds).

## 0.2.0 — handoff review fixes (2026-12-08)

- SINE: voices accumulate (chord == sum of singles, regression-tested).
- Sustain pedal: held notes keep sounding until pedal up; pedal-held slots
  protected from allocation; panic clears pedal.
- DETUNE descriptor −12..+12 st, default 0 st (A4 = 440 Hz verified).
- Glide is per-sample and block-size independent (tested at 64/256).
- Oscillator: saw polyBLEP sign fixed; square BLEP at both edges.
- ALSA PCM: strict stereo S16_LE negotiation, engine initialized with
  accepted rate/period, short writes counted as xruns.
- ALSA MIDI: pitch bend +8192 bias, SysEx framing only when absent,
  persistent parser across polls.
- MACRO1 wired to vibrato depth in SINE.
- 44/44 tests pass; ALSA-enabled build verified against staged sysroot.

## 0.1.0 — Phase 1 Core MVP (2026-12-08)

- Repo skeleton, CMake build, AGENTS.md, MIT license.
- Parameter system with stable IDs and normalized values.
- SynthEngine interface + EngineRegistry (static engines).
- VoiceManager (stealing, sustain, retrigger, all-notes-off).
- DSP: polyBLEP oscillator, ADSR, state-variable lowpass.
- SINE engine: 8 voices, velocity, pitch bend, glide, pan, 8 macros.
- MIDI 1.0 parser (running status, SysEx bounded, real-time, SPP).
- Offline audio backend + 16/24-bit WAV writer; ALSA backends (compiled
  when libasound present).
- Preset format v1 (JSON) + minimal JSON parser.
- 36 tests in 11 ctest suites, all passing on host.
- Tools: zero-render-demo, zero-usb-diag. Scripts + systemd unit.
- Docs incl. verified TRACK3R-OS integration analysis.
