# DEVELOPMENT STATUS — ZERO-OS

## 2026-12-27 — enclosure files redrawn

| Item | Status | Evidence |
| --- | --- | --- |
| Fit of the enclosure | **checked on the computer** | closed meshes; no overlap between tub, lid and knob and models of the Pi Zero, its largest plugs, the OLED, the encoder with its nut and the screws, except the thread the screws cut; openings within 0.02 mm of the Raspberry Pi drawing (`tools/zero-case/make.py` in the o3chords-web repository) |
| A printed enclosure | **not tested** | nobody has printed it; connector heights, encoder height and OLED module size are usual values, not measured on the bench unit |
| `scripts/setup-hardware.sh` | **syntax checked** | only its closing messages changed; not run on the board |

## 2026-12-26 — 36 engines, 2132 presets, effects rack, randomizer

17 new engines (9 synths, 8 simulators), the 19 existing ones rebuilt or extended, an effects rack around every engine, a
patch randomizer that works for every engine, and factory banks of 32 to 97 presets per engine. What each engine is, with
macros, parameters and preset counts: [ENGINES](ENGINES.md).

**Nobody has listened to any of it.** Sounds were judged by level, spectrum, tuning and spectrogram.

| Item | Status | Evidence |
| --- | --- | --- |
| Full suite on the final tree | **host-tested** | Release x86_64: 699 cases, 0 failed (`scripts/test-parallel.sh`) |
| Memory, undefined behaviour, data races | **host-tested** | AddressSanitizer + UBSan: 699 cases, no reports. ThreadSanitizer on the panel and engine-switch suites: no reports except four in one test (`PanelHw.WorkerDims...`), which reads the model and the display while the worker runs |
| Every preset loads and renders: finite, bounded, no DC, decays, not silent | **host-tested** | `zero-engine-check --presets presets`: 36 defaults + 2132 presets, 0 failed; also `EngineStress` |
| Banks: level, hanging tails, clipping, too-similar pairs, names, categories | **host-tested** | offline audit of every bank, 0 failures; the remaining warnings are long tails left on purpose and short, quiet percussion |
| No ARMv7 or NEON code | **checked** | all 143 cross-compiled objects are `v6KZ` / `VFPv2` (`readelf -A`); linked on the board against its own libraries |
| Load of every engine, default patch, full polyphony | **measured on the Pi Zero** | 6.3 % (`drum`) to 44.9 % (`hypersaw`); table in [PERFORMANCE](PERFORMANCE.md) |
| Load of the presets | **measured on the Pi Zero** | all 2132 at full polyphony: median 29.2 %, 128 of them above 50 %, highest 58.1 % (`elements/reactor_leak`); per engine in [PERFORMANCE](PERFORMANCE.md) |
| The daemon in real time | **measured on the Pi Zero, ALSA Loopback** | each of the 36 engines for 14 s at 256 frames, `SCHED_FIFO`, played over the ALSA sequencer (8-note chords, fast notes, all four macros moving): 0 xruns, 0 clips, slowest block 3.77 ms of 5.80 ms (`tract`) |
| Installation on the board | **done** | objects cross-compiled, linked on the board; service active, 0 restarts, 2132 presets, no panel or I2C errors in the journal, about 6.5 MB resident, 0.8 % CPU while waiting for a host. An engine was then chosen with the real knob (journal). The previous version is kept in `/opt/zero-os/backup-1226` |
| Encoder reader (edge events instead of 1 ms sampling) | **measured on the Pi Zero** | on three free pins driven by a second program: 40 of 40 detents at every speed down to 0.8 ms per edge (old reader 26), 100 of 100 next to an audio-like load (old 31), 10 short and 5 long presses, 0.05 % CPU at rest (old 7.5 %) |
| USB audio to a host, the Tracker, 64 and 128 frame periods with the new engines | **not tested** | the board is in Ethernet mode, where the USB sound card does not exist, and the Loopback cannot pace periods below 256 |
| Sound | **not auditioned** | |

Behaviour that changed for existing songs:

- `chorus_poly` plays 13 to 20 dB louder with settings stored before this version.
- `ladder_mono`, `gfunk`, `fm`, `fm6`, `westcoast` and `drum` sound different with old patches; the Felucca ports a
  little, `noise` the most. `westcoast` is polyphonic unless `MODE` says otherwise.
- Audio-rate cross modulation in `oracle` and `ladder_mono` stays in tune.

Found and fixed while integrating:

- Values sent together with the first note slid in over about 20 ms, so the first note after a preset change could start
  with the old pitch, glide or cutoff. On a silent engine they now count from the first sample
  (`EngineStress.SettingSentWithTheFirstNoteBelongsToIt`: every parameter of every engine; 569 violations without the fix).
- The effects drive left a DC offset on asymmetric waves (`FxRack.DriveLeavesNoOffset`).
- On Home the voice marks touched the last letter of a long engine name (`Brown Trombone`); found while rendering the
  README animation (`PanelScreens.TheEngineNameOnHomeTouchesNothingBelowIt`, fails with the old drawing).
- `fm6` ratios of 4x and above are exact, and the three presets filed under `gfunk` by mistake moved to their engines;
  both were listed as open on 2026-12-09.

Known limits:

- The whole effects rack adds about 13 to 16 % load. A heavy preset with every effect switched on by hand can exceed the
  budget at small periods. The randomizer stays below 60 % (measured on a chord while it auditions).
- LOOP, ARP and simulator rhythms run at their own tempo; nothing follows MIDI clock.
- `layered_pcm` needs 0.33 s to start (its waves are computed), `padsynth` 0.06 s, `wavescan` 0.4 s the first time.
- `dubsiren` horns swell in on low keys (up to 0.16 s at C2), as a real diaphragm does.

## 2026-12-26 — New panel: every screen redrawn, SOUND, RANDOM, SAVE, lock-free paths to the engine

What it does is described in [PANEL](PANEL.md). It runs on the bench unit (section above); nobody has reported yet how it looks and feels there.

| Item | Status | Evidence |
| --- | --- | --- |
| All screens, interactions, user presets, settings compatibility | **host-tested** | `Panel` 27, `PanelHw` 19, `PanelScreens` 26, `PanelBrowse` 6, `PanelRandom` 7 cases; full host suite 374 cases, 0 failed (Release, x86_64) |
| No text cut, overlapping or without a margin on any screen, for every page and parameter of every engine | **host-tested** | `PanelScreens.NoTextIsCutOrOverlapsOnAnyScreenOfAnyEngine` and `layoutIsClean()` in the other suites; the contact sheet was also checked by eye |
| Partial I2C flushes, recovery from bus errors, byte budgets | **simulator-tested** | `PanelDisplay` (13): a simulated SSD1306 decodes the real byte stream. Playing Home sends at most 5.7 kB/s (13 % of a 400 kHz bus) at 16.7 frames/s, a menu step 1.1 kB, a change of screen about 4 kB, a silent screen nothing |
| Movements end within 200 ms, never delay an input, and a frame allocates nothing | **host-tested** | `PanelMotion` (7), with a counting `operator new` |
| Paths between panel and audio thread | **host-tested** | `PanelLink` (11). ThreadSanitizer: `PanelLink`, `PanelDisplay`, `PanelMotion`, `PanelRandom`, `PanelScreens`, `PanelBrowse`, `EngineSwitch` without reports; `PanelHw` three reports, all in test code that reads the model while the worker runs. AddressSanitizer + UBSan: all `Panel*` suites, `EngineSwitch` and `Preset` without reports |
| Drawing cost | **measured on the Pi Zero** | `zero-ui-bench`, `chorus_poly`: 0.05-0.81 ms per frame, at most 1.23 % CPU (the rolling die at 25 frames/s); table in [PANEL](PANEL.md#what-it-costs). The bus time there is computed from the bytes |
| Slow jobs on the panel thread | **measured on the Pi Zero** | 80 presets listed in 16.0 ms CPU, longest slice 1.8 ms; a roll 0.5-1.0 s in slices of at most 17 ms; building the silent engine before the first roll 3 ms, but 47 ms for `padsynth` and 110 ms for `layered_pcm` (the panel stands still that long, the audio does not wait) |
| `daemon_main.cpp` with the new channel | **smoke-tested** | built with ALSA on x86_64, ran for 3 s on the `null` PCM, stopped cleanly on SIGTERM three times, 0 xruns. No GPIO or I2C on that machine, so without a panel thread |
| Look on the glass, knob feel, reported by a person; real I2C timing at 100 / 400 kHz, CPU time of the I2C driver | **not tested** | check list at the end of [PANEL](PANEL.md#what-has-and-has-not-been-checked) |

Fixed on the way (all found by reading `daemon_main.cpp` and by the new tests):

- Panel presets were parsed on the audio thread, with allocations, and handed over in two string slots that both threads
  could touch at once. They are now parsed on the panel thread and arrive as a fixed-size patch.
- Edits went out as 7-bit controllers through the MIDI queue: 128 steps, only ids below 128, and the last value of a fast
  turn was lost when the queue was full.
- The MIDI lamp and `RESET COUNTERS` were never connected in the daemon.
- The panel called `getParameter()` on the engine another thread was rendering.
- Preset files written for another engine were listed but could not be loaded. They are now left out of the list and
  named in the journal.

Known and not changed:

- Two vendored cores keep mutable static data (the Felucca phase buffers, `stmlib::Random`). The silent audition of
  RANDOM can run next to the playing engine of the same kind. On the Pi's single core the audio thread interrupts the
  audition, never the other way round, so only the audition can be disturbed; on a multi-core host it is a race.
- The I2C bus runs at the Pi's default of 100 kHz unless `config.txt` says otherwise; pages then change without sliding.

## 2026-12-11 — Panel ENGINE choice now switches the engine that plays

Reported from the board's journal (2026-12-11): choosing an engine on the OLED changed the screen but not the sound, and
the daemon logged `panel preset commands rejected: 10`. Cause, in the code: `PanelModel::selectEngine()` created and
initialized an engine of its own (`ownedEngine_`), while the audio thread kept rendering the daemon's engine
(`--engine` / `ZERO_ENGINE`, `chorus_poly` on the board). Only a LINK restore ever switched the audio thread. The panel
then sent presets for its own engine, and `loadPresetIntoEngine()` on the audio thread rejected them as an engine
mismatch.

Fix: same handoff as a LINK restore. New `EngineSwitcher` (`src/core/engine_switcher.{h,cpp}`). With a command sink
installed, the ENGINE screen sends `PanelCommand::Type::SelectEngine`; the daemon's sink only records the id
(`request()`, panel thread). The control loop creates and initializes the engine (`prepare()`, with the session's
negotiated rate and period); the block hook switches to it (`take()`, no allocation, lock or free); the control loop
takes ownership (`collect()`), retires the old engine to `zombies` and posts the new one to the panel
(`postEngine` -> `adoptExternalEngine` on the panel thread); the old engine is freed once the panel has moved over. LINK
is told the new live engine id (`setCurrentEngine`). Only one engine switch (panel or LINK) is in flight at a time: the
audio thread does not switch again until the control thread has collected the previous switch, so the control thread
always knows which engine is live. Between sessions (no audio thread, e.g. waiting for the host) the control thread
switches by itself, during the retry backoff too. Home shows `ENG >id` until the switch lands; a failed creation clears
it (`postEngineRequestFailed`). Choosing the engine that is already playing sends nothing.

Also changed: the `LinkSession` is now built with the device's negotiated rate and period (`audio.sampleRate()`,
`audio.periodFrames()`, new accessor) instead of the requested `block`, so an engine prepared for a LINK restore matches
the block size `process()` is called with when ALSA negotiates a period other than the one requested.

| Item | Status | Evidence |
| --- | --- | --- |
| `EngineSwitcher`: prepare / take / collect, latest request wins, unknown engine fails, no second switch before collect | **host-tested** | `EngineSwitch.*` (4 unit tests) |
| Daemon handoff with real threads: panel picks `westcoast` while `chorus_poly` plays; the audio thread renders westcoast, the panel points at it, a westcoast preset from the panel loads with 0 rejections, the old engine is freed | **host-tested** | `EngineSwitch.DaemonHandoffSwitchesThePlayingEngineAndItsPresetsLoad` (models the daemon's block hook and control loop; it does not run `daemon_main.cpp` itself) |
| Panel model: SelectEngine sent instead of a panel-owned engine, `ENG >id` while pending, adoption, failure, re-choosing the live engine | **host-tested** | `Panel.EngineChoiceWithSinkAsksTheHostAndKeepsTheLiveEngine`, `Panel.EngineChoiceOfTheLiveEngineSendsNothing`, `Panel.FailedEngineSwitchDropsThePendingChoice`, `Panel.EngineChoiceWithoutSinkStillSwitchesLocally` |
| Full host suite | **host-tested** | ALSA-enabled Release build (headers from Ubuntu's `libasound2-dev`, unpacked, not installed): `ctest` 36/36 run serially, `zero_tests` 296 tests. ThreadSanitizer: `EngineSwitch`, `Panel`, `Track3rLink` without reports. AddressSanitizer: the same filters, no reports. `zero-os-daemon --offline` smoke render OK. |
| `daemon_main.cpp` changes (switch in the block hook, control-loop collect/prepare, switch between sessions) | **compiled only** | builds with ALSA on x86_64, no warnings in the changed files; no automated test runs the daemon's ALSA path |
| On the Pi Zero (OLED ENGINE -> sound changes, presets of that engine load, journal shows `panel engine switch applied` and no rejections) | **not tested** | not built or installed on the board in this session |

Pending hardware check: build and install the daemon on the board, then on the OLED go ENGINE -> pick an engine other
than the one playing -> play notes (the timbre must change) -> PRESET -> pick a preset -> play. In the journal expect
`[zero-os] panel engine switch applied: engine <id>` and, at the next stop, no `panel preset commands rejected` line.
Creating some engines on the Pi Zero may take a while; while it runs the control loop does not poll MIDI (same as a
LINK restore), so notes played during the switch arrive late. That time was not measured.

Found on the board in the same journal, not addressed here: with panel PERIOD 128 the daemon logged `xruns=2386` and
`worst_block_ms=33.90` against a 2.90 ms budget. This is in line with the 2026-12-09 measurements below
(`chorus_poly` at 128: hundreds of xruns, one run with a 53.9 ms worst block). `worst_block_ms` times only
`engine->process()`. Separately, the panel's preset load runs `loadPresetIntoEngine()` (JSON parse, allocation) inside
the block hook, on the audio thread, which breaks the real-time rules in AGENTS.md. That is outside the timed region
and was not changed here.

Test-run note (pre-existing): under `ctest -j` the `PanelHw` settings-file tests fail at random, because
`zero_tests_all`, `suite_panel` (its filter `Panel` also matches `PanelHw`) and `suite_panel_hw` write the same
`zero_panel_settings_test.conf` at the same time. Serial `ctest` passes.

## 2026-12-09 (night, 3) — 141 new factory presets (62 -> 203), all 19 engines

New preset files only; no engine code and no existing preset changed. Per engine: sine 6 (its first bank),
westcoast 6, fm 8, digital 7, gfunk 10, chorus_poly 7, ladder_mono 7, layered_pcm 7, padsynth 6, analog 8, phase 7,
lofi 9, trio 8, noise 7, wheel 9, fm6 9, physical 6, plaits 8, drum 6. `presets/gfunk/` gains the high portamento lead
(Worm Lead: saw, glide 0.14 s, delayed vibrato) and five relatives (Fat Worm, Hollow Worm, Lazy Slide, Nasal Whine,
Sunset Whistle), plus Sub Slide, Saw Thump, Tri Pocket and Clav Poke; `presets/ladder_mono/worm_whine.json` is the same
idea on the ladder filter (vibrato there is CC 1 only). Every new file lists the engine's full parameter set.
`Panel.PresetListAndLoadAppliesValues` asserted exactly 4 westcoast presets; it now asserts `>= 4`.

| Item | Status | Evidence |
| --- | --- | --- |
| Files well-formed: version 1, engine id = folder, values in [0,1], unique names, full key sets | **host-tested** | static script over the 141 new files: 0 violations |
| Every preset loads into its engine and renders finite, bounded, non-silent, DC-free audio | **host-tested** | `ctest` 36/36 suites, `zero_tests` 287 passed, 0 failed (`EngineStress`: "203 factory presets rendered"); `zero-engine-check --presets presets`: 222 renders, 0 failed. The first run failed the DC check on `phase/phase_pad` and `lofi/one_bit_octaves`; both were re-voiced and pass. |
| The patches sound like their names | **not auditioned** | Voiced from the DSP code and from offline measurements (peak, attack/sustain/tail level, spectral centroid) on the host; nobody has listened to them. Legato renders of the leads: `samples/gfunk/*_legato.wav`, `samples/ladder_mono_worm_whine_legato.wav` (git-ignored). |
| On the Pi Zero (CPU load, OLED preset list with 10+ entries per engine) | **not tested** | Not built or deployed on hardware. |

Found while voicing, not fixed (pre-existing):

- (Fixed 2026-12-26.) **FM6 operator ratios of 4x and above play lower than labelled.** `Fm6Engine` converts the ratio to a power-of-two
  coarse step, but the vendored core's coarse table is linear (DX7 style). Measured with one sine operator on note 60
  (261.6 Hz): ratio 2 -> 523 Hz (correct), ratio 4 -> 786 Hz (3x), ratio 8 -> 1044 Hz (4x). The new FM6 presets stay at
  3.5x or below, where the mapping is exact. Fixing it would change the shipped Inharmonic Bell (5.4x).
- **PHYSICAL `BOW` gave no sustain** in offline renders (a held STRING/MODAL note with BOW 0.6..0.7 decayed like a struck
  one), so no bowed presets were added. `DECAY` on that engine is damping: higher is shorter.
- (Fixed 2026-12-26.) **The panel lists every file in `presets/<engine>/` but refuses to load one written for another engine**, so
  `presets/gfunk/{electric_keys,soft_chord_stab,vowel_hook}.json` (engine `fm` / `digital`) show up under G-FUNK and do
  nothing when pushed.
- PLAITS MODAL patches reach the engine's internal clamp (peak 0.99) at any VOLUME, as the existing Modal Bell does.

## 2026-12-09 (night, 2) — Panel: Preset screen previews on turn, push accepts

Turning the encoder on the Preset screen moves the cursor and, once it has rested `kPreviewSettlePolls` worker polls
(5 x 20 ms), loads that preset; push keeps it and returns Home; long push returns Home and reloads the preset loaded on entry
(not possible when the entry sound was the unloaded factory patch). The delay is deliberate: the panel worker drains all pending
detents in one pass and the daemon hands presets to the audio thread through a two-slot buffer, so a load per detent could rewrite
a slot the audio thread is still reading.

| Item | Status | Evidence |
| --- | --- | --- |
| Preview after rest, push accepts + Home, long push restores, cursor starts on the loaded preset | **host-tested** | `Panel.PresetTurnPreviewsAfterTheKnobRestsPushKeepsAndGoesHome` passes. Not run against the old code. |
| Real OLED/encoder, audible preview on the Pi | **hardware (owner-confirmed)** | 2026-12-09, after the 20:16 install: the project owner reported that Preset turn-to-preview and push-to-accept work on the bench board. Reported by the owner, not measured by a command in this session; the long-push cancel was not itemised in the report. |
| Full host suite | **host-tested** | Release `zero_tests`: 287 passed, 0 failed (36 suites); ASan + UBSan build: 287 passed, 0 failed, no reports. The stale `size() == 4` westcoast preset-count assertion in `Panel.PresetListAndLoadAppliesValues` was relaxed to `>= 4` (the factory set grew to 203 presets). An earlier run, while preset files were still being added, also showed `EngineStress.NoDcOffsetOnDefaultPatchesAndFactoryPresets` failing on two presets; it passed on the final tree. |
| Daemon rebuilt on the Pi and installed | **hardware** | 2026-12-09 20:16: sources synced to `~/zero-os-deploy/src-usb`, `tools/zero-os-daemon` built natively (`BUILD_EXIT=0`), old binary kept as `zero-os-daemon.prev9`, new one installed, 203 presets copied to `/opt/zero-os/share/zero-os/presets`, `zero-os.service` restarted: active, same sha256 as the built binary, panel started. The owner then exercised the macro push and the Preset turn/push on the OLED and encoder and confirmed both fixes (owner report, see the two rows above). |

## 2026-12-09 (night) — Panel: confirmed macro value no longer reverts on screen

Reported: on the Macros screen, setting a value and pushing the encoder made the displayed value go back to the
initial one. Cause found in the code: with the daemon's command sink the push queues CC 21..24 and the audio thread applies
it at its next block, but the panel redrew immediately from `engine->getParameter()`, which still held the old value, and
nothing redrew it afterwards. Fix: `PanelModel` keeps a pending value per macro until the engine reports it (within one CC
step) or `kPendingMaxPolls` worker polls (about 1 s) pass; `PanelWorker::run` calls `pollPending()`. The daemon now rounds the
CC value (`lround`) instead of truncating it.

| Item | Status | Evidence |
| --- | --- | --- |
| Pending value held until the engine applies it; dropped after the timeout when it never does | **host-tested** | `Panel.ConfirmedMacroValueSurvivesTheAsyncCommandPath` (deferred sink like the daemon's); host `ctest` 36/36 suites, `zero_tests` 286 passed, 0 failed. I did not run the new test against the old code to see it fail. |
| On the real OLED/encoder with the daemon | **hardware (owner-confirmed)** | After the 2026-12-09 20:16 install the project owner reported the macro value now stays after a push on the bench board (owner report, not a command run here). Check used: Macros > push a macro > rotate > push; the bar must stay at the chosen value. |

## 2026-12-09 (late) — Settings > PERIOD (64 / 128 / 256 / 512) on the panel

New `PERIOD` row in Settings (`blockFrames` in `PanelSettings`, `block=N` line in `panel.conf`, written only
once a value was chosen; invalid values are ignored on load). Confirming it calls the daemon through
`PanelWorker::setSettingsListener`; the daemon ends the audio session and reopens the device with the new period
without restarting the process (the reopen loop from the audioface/standalone profiles). At start the saved `block=`
wins over `--block` / `ZERO_BLOCK`. The row shows frames/ms (`128/2.9`) and, until a value is picked, the period the
daemon runs with.

| Item | Status | Evidence |
| --- | --- | --- |
| Settings model, file format, worker listener | **host-tested** | `Panel.PeriodRowStartsFromTheRunningBlockAndNeedsConfirmation`, `PanelHw.SettingsFileKeepsOnlyTheOfferedAudioPeriods`, `PanelHw.WorkerCallsTheSettingsListenerOnlyWhenASettingIsConfirmed` (the last two fail when the listener call or the period validation is removed); host and ASan+UBSan 285/285, 36 suites |
| Same tests compiled and run natively | **hardware (build + unit tests)** | Pi Zero: `270 passed, 0 failed` |
| Saved period applied at daemon start | **hardware** | `block=512` / `block=128` in `/var/lib/zero-os/panel.conf` + service restart: the Loopback stream negotiated `period_size` 512 / 128; no line: 256 (the service env); journal: `audio period: 512 frames (panel setting)` |
| Changing the period from the OLED while running (reopen without restart) | **not tested on hardware** | needs the encoder; the daemon-side reopen on a period change has no automated test (ALSA code is not built on the host) |
| Row drawing on the real OLED | **not tested** | simulator render only |

Caveats: the board runs on the ALSA Loopback in ethernet mode, which keeps real time only at 256 and 512 (measured
earlier: 42 % at 128, 13 % at 64); the period is applied either way but low values make the Loopback bench meaningless
for timing. Changing the period stops sounding notes and re-initialises the engine. The README's `oled-sheet.png` and
`docs/images/oled-settings*.png` still show the older 7-row Settings screen (they were not regenerated).

## 2026-12-09 (night) — `--block N` added; block size vs latency measured on the Pi (Loopback only)

`zero-os-daemon --block N` (32..2048 frames, default 256) sets the audio period; the log line now
prints requested and negotiated frames; `scripts/latency-bench.sh` takes `ZERO_DAEMON_ARGS="--block 128"`.
Built natively on the Pi (0 errors). The installed `/opt/zero-os` daemon is still the previous build (no `--block`).
No new unit test (option parsing is exercised only by running the daemon: host `--offline --block 128` renders,
`--block 8` is rejected).

All below is **real hardware (Pi Zero), ALSA Loopback subdevice 3, SCHED_FIFO 20, engine `sine`**, 4 runs each,
40 notes per run, median latency per run:

| Block | Run medians (ms) | Daemon xruns | Daemon frames in 10 s of wall clock (should be about 441000) |
| --- | --- | --- | --- |
| 256 | 40.6, 19.7, 19.3, 40.6 | 0 | 439552 |
| 128 | 19.3, 40.2, 39.8, 19.3 | 0 | 184960 (42 %) |
| 64 | 39.5, 19.2, 39.5, 39.4 | 0 | 56960 (13 %) |

What this shows, and what it does not:

- **Block size did not change the 19 ms / 40 ms pattern.** It stays bimodal per run at 256, 128 and 64.
- **The Loopback clock does not run in real time with periods below 256 on this board.** At 128 and 64 the daemon
  wrote only 42 % and 13 % of the frames a real-time device would take, with no xruns reported (the device itself
  was slow, so the writer simply blocked). Therefore the 128 and 64 latency numbers say nothing about real latency
  and **latency at small blocks is NOT measured**. The cause of the slow Loopback clock was not investigated.
- The Loopback result casts doubt on whether the 19/40 ms pattern is a property of the daemon at all; see the USB
  section below for the real-clock measurement.
- Chord load (8 notes, 10 s, via Loopback): plaits 0 xruns at 256/128/64; chorus_poly 0 xruns at 128/64 and capture-side
  xruns=109 at 256 once. These runs are also Loopback-paced, so at 128/64 they ran slower than real time: not a
  valid margin test.
- Device-independent DSP cost, `--offline` smoke render of 10 s of audio, wall time on the Pi (includes startup and
  WAV write): sine 0.95-1.0 s, plaits 5.4 s, chorus_poly 8.0-8.2 s, the same at every block size. So the average
  DSP cost does not grow with smaller blocks, but chorus_poly already uses about 80 % of the core on average
  in this phrase, and the worst-case block at a 64-frame budget (1.45 ms) was not measured.

### Same test over the real USB audio path (UAC2 gadget), host-side clock

**Real hardware**, 2026-12-09 ~17:05-17:20. Board switched with `scripts/uac2-bench.sh up --revert-after 30` (composite
ECM + UAC2 + MIDI; Ethernet/SSH stayed up; runtime only, auto-reverts to `g_ether`). Test daemon (`build-usb`, `--no-link`,
root, SCHED_FIFO 20 confirmed with `ps -L`) on `hw:CARD=UAC2Gadget,DEV=0`, engine `sine`. The host (Linux x86_64) runs
the probe: it sends the MIDI note-on to the board's USB MIDI port and records the board's USB audio capture, so
**one host clock** times the whole path (USB MIDI -> `f_midi` -> daemon -> audio block -> UAC2 -> USB -> host capture).
Probe period 64 frames (1.45 ms granularity), 40 notes per run:

| Block | Median per run (ms) | Min - max (ms) | Runs |
| --- | --- | --- | --- |
| 256 | 29.8, 31.2 | 26.2 - 33.9 | 2 |
| 128 | 17.2, 16.7 | 14.6 - 19.7 | 2 |
| 64 | 9.9 | 8.8 - 11.0 | 1 |

- Latency scales with the block size as expected (about 256 -> 30 ms, 128 -> 17 ms, 64 -> 10 ms). The 19 ms / 40 ms
  bimodal pattern seen on Loopback did **not** appear in these 5 runs, which supports (does not prove) that it was a
  Loopback artifact; the Loopback numbers above should not be used as latency figures.
- 0 missed notes, 0 capture xruns in every run.
- Load over this path, 8-note chord for 20 s (plus about 14 s warm-up): `chorus_poly` at 128 and 64, `plaits` at 64 ->
  daemon `xruns=1`, `clips=0`. The same `xruns=1` appears with no load at all (idle `sine` runs), so it is most
  likely the stream teardown when the host closes the capture; that attribution was not isolated. Sound was present
  (daemon peak 0.100 / 0.103 / 0.375). Not tested: heavier voice counts than 8 notes, other engines, long soak.
  The daemon's `late blocks` and per-window load were not read out (only the exit counters).
- Observation: if the daemon opens the UAC2 gadget PCM while the host is not capturing, it stops almost at once
  (`audio stopped: frames=256..512`). Here the probe's capture was always started first. How the installed service
  behaves in that situation (it has `Restart=always`) was not tested.
- 128 and 64 were run with a build from `build-usb` that is NOT installed in `/opt/zero-os`; the live service still
  uses the previous binary and 256 frames.

### Worst block time and xruns by engine and block (UAC2 path, 8-note chord, 20 s, board with its own CPU)

**Real hardware**, same setup, 2026-12-09 ~18:05-18:20. The daemon's final line now also prints `worst_block_ms` (slowest
`engine->process()` call) and `budget_ms` (period length). `xruns=1` is the idle baseline (see above), so read it as 0.
The live service was stopped for the repeated runs (it also runs `chorus_poly` and competes for the single core).

| Engine | Block | Budget (ms) | Worst block (ms) | Daemon xruns, one entry per run |
| --- | --- | --- | --- | --- |
| plaits | 128 | 2.90 | 2.05 | 1 |
| plaits | 64 | 1.45 | 1.15 - 1.31 | 1, 1 |
| chorus_poly | 256 | 5.80 | 7.81 / 5.74 | 138, 1 |
| chorus_poly | 128 | 2.90 | 4.14 - 5.25 (one run 53.9) | 2242 (live service also running), 379, 333, 436, 418, 1 (one earlier run, live service running) |
| chorus_poly | 64 | 1.45 | 1.26 - 1.42 | 1, 1, 1, 1 |

- **`chorus_poly` with 8 simultaneous notes is at the limit of the Pi Zero at every block size**: its slowest block is
  between 87 % and 135 % of the budget. At 128 it produced hundreds of xruns in 6 of 7 runs; at 256 in 1 of 2;
  at 64 it stayed clean in all 4 runs but with only about 2-13 % margin on the worst block.
- The pattern across block sizes is **not monotonic and the cause was not found** (64 clean, 128 dirty, 256 mixed). A
  per-block cost that depends on the block size (cache working set) is a guess, not tested.
- `plaits` (8 notes) is clean at 128 and 64 with 30-60 % of the budget unused on the worst block.
- So **128 is not safe for every engine**; sine and plaits passed, chorus_poly did not. Only these three engines were
  tried and only with a chord of 8 notes at once.

### Persistent USB audio mode on the bench board (2026-12-09 ~18:55, real hardware)

Installed on the Pi (nothing else touched): `usb-mode.sh` and the current `setup-usb-gadget.sh` in
`/opt/zero-os/libexec/zero-os/` (old `setup-usb-gadget.sh` kept as `.bak.<epoch>`), `zero-usb-mode.service` and
`zero-usb-mode.path` in `/etc/systemd/system`, both enabled. `/var/lib/zero-os/panel.conf` (backup `.bak.<epoch>`) now
holds `usb_mode=audio`, written the way the panel writes it (temp file + atomic rename).

- Before the switch, with the board in `ethernet`: rewriting `panel.conf` triggered `zero-usb-mode.service` through the
  `.path` unit and it answered `already in ethernet mode: nothing to do`. `usb-mode.sh` refuses to touch the controller
  while the `uac2-bench` gadget is up (seen), so that one had to be taken down first.
- After `usb_mode=audio`: the gadget changed, the host (Linux) saw card `ZERO-OS Synth` and its MIDI port, the Ethernet link
  and SSH are **gone by design** (this mode has no Ethernet; the Pi Zero has no Wi-Fi). From the host side only:
  3 chord runs (4 notes, USB MIDI -> `f_midi` -> daemon -> UAC2 -> host) peaked 0.120 / 0.142 / 0.140, and the latency probe
  gave median 16.4 ms (min 14.3, max 18.5, 30 notes, 0 misses) with `chorus_poly`, block 128 (single notes only).
- **Reboot (power cycle by the user, ~18:58): passed.** The board came back in audio mode by itself: the host saw the
  composite gadget (`1d6b:0104`) and card `ZERO-OS Synth` about 80 s after the check started, with no Ethernet interface;
  without any manual step 2 chord runs peaked 0.122 / 0.126 and the latency probe gave median 16.6 ms (min 14.8, max 18.8,
  30 notes, 0 misses). Seen only from the host: nothing on the board could be inspected (no SSH).
- **Panel-driven switch back (OLED), 2026-12-09 19:03: passed.** The user set USB MODE > ETHERNET on the OLED and
  reported it. On the board: `panel.conf` was rewritten by user `zero-os` (the daemon) at 19:03:54 with `usb_mode=ethernet`,
  `zero-usb-mode.service` ran at 19:03:55 (`audio -> ethernet`, `ethernet mode active` two seconds later), `g_ether` was
  active and SSH answered about 10 s after the check started. The journal also shows the boot-time apply at 18:56:41 (up
  9 min at 19:04), i.e. `ethernet -> audio` applied by the unit at boot. In ethernet mode the card `UAC2Gadget` does not
  exist: the service stayed `active/running`, `NRestarts=0`, logging `audio/MIDI open failed ... retrying in 8000/10000 ms`
  (the reopen path with a missing card, not only with a host that is not capturing).
- **Not tested:** a macOS/Windows host, a boot without the host connected, whether the OLED shows the CPU readout
  (not reported yet). Board left in ethernet mode (SSH available). Nothing else could be checked on the board itself after the
  switch because there is no way in.
- **Way back to SSH (not yet exercised):** on the OLED, Settings > USB MODE > ETHERNET; or on a PC mount the SD card's root
  filesystem and change `usb_mode=audio` to `usb_mode=ethernet` in `/var/lib/zero-os/panel.conf`.

### Service pointed at the UAC2 gadget (2026-12-09 ~18:35-18:50, real hardware)

`ZERO_PCM` in `/etc/zero-os/zero-os.env` is `hw:CARD=UAC2Gadget,DEV=0` (backup `zero-os.env.bak.<epoch>`), the board is in
the composite gadget mode (`uac2-bench.sh up`, dead-man re-armed to 4 h: it returns to `g_ether` and the PCM then
disappears), `ZERO_BLOCK=128`, engine `chorus_poly`.

Problem found first (old daemon): with no host capturing, the daemon stopped at once (`frames=512`), systemd restarted it
and after 5 restarts in 30 s the unit went to `failed (start-limit-hit)` (reproduced twice); and nothing connected the
gadget's `f_midi` sequencer port to the daemon (a manual `aconnect` worked but was lost at every restart).

Fix, in the daemon (audioface profile, `src/app/daemon_main.cpp`, `AlsaMidiBackend::connectGadgetMidi`):
- When the PCM cannot be opened or stops (host not streaming), the daemon no longer exits: it reopens with backoff
  (1 s doubling up to 10 s; the backoff restarts after a session longer than 5 s). Without `--require-alsa` the old
  limit of 30 failed opens then falls back to the offline render stays.
- The control thread connects the `f_midi` client both ways at session start and re-checks every 2 s (idempotent).

Tests: **real hardware only**; this code is behind `ZERO_HAS_ALSA` and the host build does not compile it (host suite
still passes; the ALSA files were only syntax-checked on the host with `-Wall -Wextra` against the Pi's headers). No unit
test covers the loop.
- No host capturing: service stayed `active/running`, same PID, `NRestarts=0`, retry messages with 1, 2, 4, 8, 10 s backoff.
- Host captures and sends 4 notes over USB MIDI (host probe, `--warmup 25`): the service started streaming by itself and
  the host recorded audio, peak 0.117, with **no manual `aconnect`**. Repeated once after the first session ended
  (capture closed, daemon waited, capture reopened): peak 0.120, same PID, `NRestarts=0`.
- The temporary `uac2-wait.conf` workaround drop-in was removed; the unit is back to its default restart settings.
- Not tested: a real desktop host that opens the capture by itself, the panel across many cycles, long soak, SCHED_FIFO in
  the second and later sessions (the audio thread is created per session; it was seen as `FF` only in the first).
- Observation: daemon `printf` output reaches the journal only when the stdio buffer flushes (several lines arrive late,
  e.g. at the end of a session); not changed.
- Still true: the service plays on this gadget only while the board stays in the composite mode (runtime, not persistent).

### Service on the board set to 128 frames (2026-12-09 ~18:19)

Done on the Pi only: `/opt/zero-os/bin/zero-os-daemon` replaced by the build with `--block` and `worst_block_ms`
(previous binary: `zero-os-daemon.prev6`), `ZERO_BLOCK=128` added to `/etc/zero-os/zero-os.env`, and
`--block ${ZERO_BLOCK}` added to `/etc/systemd/system/zero-os.service.d/panel.conf` (backups `*.bak.<epoch>` next to
both). The service is active, SCHED_FIFO 20, `NRestarts=0`. **It still plays on the Loopback PCM**, which does not
keep real time at 128: `hw_ptr` advanced 95602 frames in 5 s (43 % of real time). So this board's service is a
bench instance; its engine is `chorus_poly`, the one that did not pass at 128. The repo's `systemd/zero-os.service`
only gained the `ZERO_BLOCK` hook with default **256** (unchanged behaviour); `docs/INSTALLATION.md` documents it.

Reproduce: `tools/latency_probe.cpp` on the host (needs ALSA headers; here borrowed from the Pi toolchain and linked
against the runtime `libasound.so.2`): `probe --dest <host MIDI client:port of the board> --cap hw:CARD=Synth,DEV=0
--mode latency --count 40 --warmup 12`, started before the daemon so the gadget is streaming.

## 2026-12-09 (evening) — CPU readout on the Home screen (audio-thread DSP load)

Committed as `cd1df83`. Installed on the Pi on 2026-12-09 16:22 (only `/opt/zero-os/bin/zero-os-daemon` replaced;
previous binary kept as `zero-os-daemon.prev5`; `zero-os.service` restarted, active, `NRestarts=0`). The other
install steps (systemd USB-mode units, scripts in `libexec`) were NOT run, so the panel USB MODE setting still has no
root-side applier on this board.

Hardware observation after the restart (`ps -L`): the audio thread runs as `FF` (SCHED_FIFO) priority 20 under the real
unit (`User=zero-os`, `LimitRTPRIO=20`).

| Item | Status | Evidence |
| --- | --- | --- |
| `LoadMeter` / `AudioTelemetryChannel` / `TelemetryBridge` / `PanelWorker` poll (200 ms) | **host-tested** | 7 `AudioTelemetry.*` tests, `Panel.HomeShowsTheCpuLoadFromTelemetry`, 2 `PanelHw.*` tests; host suite 282/282 |
| Same code compiled and tested natively on the Pi Zero | **hardware (build + unit tests)** | daemon built in 7 min 44 s, tests in 5 min 23 s, 0 errors; `./tests/zero_tests` -> `267 passed, 0 failed, 0 skipped`; the telemetry tests above all PASS on ARMv6 |
| Real `AlsaAudioBackend` publishing load on the Pi | **not tested** | only the offline backend is covered by a test; the ALSA path compiles but was not run with the readout |
| `CPU nn%` drawn on the real SSD1306 | **installed, not yet confirmed** | daemon runs; nobody has looked at the OLED yet |

What the number is: render time per 256-frame period divided by the period length, averaged over ~250 ms windows.
It is the audio thread's DSP load, **not** whole-system CPU. It shows `CPU --` when the snapshot is older than 1 s.

Pending physical test: install the new daemon, restart `zero-os.service`, play a chord on a heavy engine and
confirm the Home screen shows a plausible, changing percentage; compare it with `zero-latency-probe`/daemon logs.

## 2026-12-09 (later) — Pi Zero: native daemon build, MIDI-to-sound latency and xruns measured

All **real hardware** (Pi Zero, `no3z@10.12.194.1`), run this session. Source: commit `227f084`, copied to
`~/zero-os-deploy/src-usb`, built in `build-usb` with the Pi's g++ 14.2 from the generated `Makefile.ui4`
(`-march=armv6zk -mtune=arm1176jzf-s -mfpu=vfp -mfloat-abi=hard`, ALSA headers from the extracted `.deb`).

| Item | Status | Evidence |
| --- | --- | --- |
| Native build of `zero-os-daemon` + `zero_tests` (ALSA on) | **hardware, works** | `readelf -A`: `Tag_CPU_arch: v6KZ`, `Tag_FP_arch: VFPv2`, no Advanced SIMD tag. Daemon about 33 min (00:25 to 00:58 Pi time, single core, `nice`), 3rd-party libs reused from `build-test`. **Trap hit:** sources copied from the host kept host mtimes (2 days ahead of the Pi clock), so `make` saw every object as stale and recompiled everything on each run; fixed by re-dating `src-usb` to the past. Nothing was installed or restarted: the live service still runs the old binary. |
| Unit tests on the Pi | **hardware, 257/257** | `./tests/zero_tests` -> `257 passed, 0 failed` in 54 s, including `Panel.UsbModeNeedsConfirmationAndCancelKeepsTheOldMode` and `PanelHw.SettingsFileRoundTripsAndSanitizes`. 15 fewer than the host's 272: the Pi's Makefile source list predates `EngineStress`. |
| `SCHED_FIFO` for the audio thread | **hardware, works as root** | `ps -L`: audio thread `FF` rtprio 20 when the daemon runs as root; `TS` (normal) as `no3z` (`RLIMIT_RTPRIO` 0, falls back silently). First time this path was exercised on the board. Not yet checked under the installed unit (`User=zero-os`, `LimitRTPRIO=20`). |
| MIDI -> sound latency | **hardware, measured, NOT explained** | `scripts/latency-bench.sh` + `zero-latency-probe`: a second daemon on Loopback subdevice 3 (256-frame blocks at 44.1 kHz, device buffer 4 periods), engine `sine`, ALSA sequencer note-on to first sample above -54 dBFS on the Loopback capture side, 40 notes per run, capture period 64 frames (1.45 ms). See below. |
| Daemon xruns, 8 held notes for 20 s | **hardware, measured** | `sine` (8 voices): **0 and 0** with `SCHED_FIFO`, **33 and 46** without. `plaits` (6 voices, 8 notes): 0 with and 0 without (one run each). Latency-only runs (no held chord): 0 xruns in all 5. |

Latency, median per run (min / max in brackets), `sine`:

| Scheduling | Runs |
| --- | --- |
| `SCHED_FIFO` 20 | 40.7 (39.2-41.9), 19.3 (19.0-19.6), 40.7 (39.7-41.7), 40.8 (39.8-41.7), 19.6 (18.5-19.9) |
| normal | 18.8 (18.3-39.5, p95 39.4), 19.1 (18.3-38.9, p95 38.9), 39.2 (18.7-41.1), 39.4 (19.2-40.9) |

What this shows and does not: each run sits at about **19-20 ms or about 40-41 ms**, a gap of roughly 21 ms (about 4
periods of 256 frames). Real-time scheduling does **not** decide which: both values appear with and without it, and
non-real-time runs sometimes switch between the two inside one run. The cause is **not established**. A plausible
reading is how full the 4-period device buffer happens to be (a full buffer behind a blocking writer versus a
nearly dry one), but nothing in this session measured the buffer fill. An earlier claim in this session that
real-time scheduling doubles the latency was an artefact of two runs and is withdrawn. Limits: Loopback only (no
USB/UAC2, no DAC), one board, one engine (`sine`), probe is an ordinary process (its own capture xruns, 0-4, are
not the daemon's), `plaits` latency not measured, installed-unit scheduling not checked.

## 2026-12-09 — UAC2 audio captured on real hardware; USB mode switch (panel setting)

Test types are kept apart: **hardware** = run on the Pi Zero (`no3z@10.12.194.1`, kernel 6.18.65+rpt-rpi-v6) with
the Linux x86_64 dev machine as USB host; **simulator** = host-only unit/shell tests.

| Item | Status | Evidence |
| --- | --- | --- |
| UAC2 + ECM + MIDI composite gadget (`scripts/uac2-bench.sh up`) | **hardware, works** | The first `up` failed: `g_ether` reports an unset MAC as the literal `(null)`, which ConfigFS rejects (`Invalid argument`); the board had to be power-cycled. Fixed (only real MACs are used; the host MAC comes from the `usb0` neighbour entry), plus an error-path rollback to `g_ether` and a journal log. Re-run: gadget bound, SSH/ping and the host interface name unchanged, host sees card `ZERO-OS Synth`. `uac2-bench.sh check` (build without binding) passes. |
| UAC2 audio path Pi -> host through that gadget | **hardware, 14/14 EXACT** | `scripts/uac2-capture.sh`: 14 two-second WAVs rendered on the Pi (`zero-engine-check`: analog, digital, chorus_poly), played with `aplay` into the gadget, recorded on the host with `arecord` (hw:1,0, S16_LE 44.1 kHz stereo); `tools/uac2_compare.py`: `mismatched_frames=0 max_abs_diff=0 dropout_frames=0` on every file. Proves the USB audio transport only, not the daemon's ALSA backend and not macOS/Windows. `zero-engine-check` marks these 2 s renders `FAIL: note-not-decaying`; not investigated (it is a render check, unrelated to the transport). |
| **Bug found: `setup-usb-gadget.sh` (production audio gadget) gave MIDI but no audio on Linux** | **hardware, fixed** | With MIDI linked before UAC2 the host logged `3:1 : bogus bTerminalLink 2` and created no PCM. Linking UAC2 first fixes it: with the audio-only gadget (no Ethernet) one WAV played by the Pi was recorded on the host **EXACT** (`mismatched_frames=0`). The cause is inferred (two Audio Control interfaces), the ordering effect is measured. |
| Panel Settings row **USB MODE** (ETHERNET / AUDIO), persisted as `usb_mode=` | **simulator-tested** | `Panel.UsbModeNeedsConfirmationAndCancelKeepsTheOldMode`, `PanelHw.SettingsFileRoundTripsAndSanitizes`; full suite `./build/tests/zero_tests` -> **272/272**. Not exercised on the real OLED/encoder: the daemon was **not** rebuilt or deployed on the Pi. |
| `scripts/usb-mode.sh` + `zero-usb-mode.{path,service}` (root-side applier) | **simulator + partial hardware** | `tests/test_usb_mode.sh` (fake UDC, `--dry-run`: parsing of the untrusted settings line, idempotency, refusal on a foreign controller, no-controller case; a mutation of the parsing regex makes it fail). **Hardware:** explicit `usb-mode.sh audio` then (dead-man timer) `usb-mode.sh ethernet`, run as transient systemd units: ethernet -> audio in ~2 s, back in ~4 s, host interface name unchanged. **Not tested on hardware:** `apply` driven by the panel file, the `.path`/`.service` units (only `systemd-analyze verify` on the dev host, clean apart from the missing binary; plus a user-level `PathChanged` unit on the dev host that fired on every atomic temp-file + rename write, the way the panel saves, not checked on the Pi's systemd), `install.sh`/`uninstall.sh` changes (`bash -n` only), the `zero-os.service` restart after a switch (skipped on purpose with `ZERO_NO_DAEMON_RESTART=1`: live daemon on the bench board). |

Caveat to read before using it: **AUDIO mode has no Ethernet**, so a USB SSH session is lost; ETHERNET is the default
and the way back is the panel. For both at once use `scripts/uac2-bench.sh` (runtime only). See
[USB_GADGET.md](USB_GADGET.md).

Pending physical test (needs the daemon rebuilt on the Pi, about 1 h natively): `sudo scripts/install.sh`, then on the
panel Settings > USB MODE > AUDIO (confirm with the push button); expect `journalctl -u zero-usb-mode` to show
`ethernet -> audio`, `zero-os.service` restarted, and the host to list a `ZERO-OS Synth` sound card and MIDI port.
Set it back to ETHERNET from the panel and expect the USB Ethernet link to return.

## 2026-12-08 (late) — every-engine stress sweep: bugs found and fixed; host AND Pi Zero tested

New `EngineStress` suite (15 cases, all 19 engines + 62 factory presets), a real ASan+UBSan build, and the
`zero-engine-check` tool (see [TESTING.md](TESTING.md)). The sweep found and this session fixed the items in
the CHANGELOG entry of the same date. Evidence, all run this session on the x86_64 dev host (g++ 13.3):

| Item | Status | Evidence |
| --- | --- | --- |
| Full suite, Release | **simulator-tested, pass** | `./build/tests/zero_tests` -> **271/271**; `ctest --test-dir build` -> 34/34 |
| Full suite, ALSA-enabled build | **compile+test pass on host** | `./build-alsa/tests/zero_tests` -> 271/271 |
| Full suite, ASan + UBSan (`-fsanitize=address,undefined`, no recover) | **pass, no reports** | fresh build dir (the existing `build-asan` had **no** sanitizer flags, only `-g`); `UBSAN_OPTIONS=print_stacktrace=1 zero_tests` -> 271/271, exit 0. Before the fixes this build reported: Plaits heap overflow, 2 UBs in vendored Felucca code, 2 leaked DSP instances |
| `zero-engine-check --presets presets` (host, FTZ on) | **81/81 renders ok** | 19 default patches + 62 presets: finite, peak <= 1.0, non-silent, |DC| <= 0.02, decays after note-off, faster than real time |
| **Pi Zero (ARMv6, native build on the board)**: engine test suites | **real hardware, pass** | `no3z@10.12.194.1` (`armv6l`, hostname `zerosynth`) over the USB-Ethernet link. Reduced native build (engines, presets, parameters, voice manager, DSP; no UI/LINK/MIDI/app code) from a Makefile generated from the CMake compile commands with `-march=armv6zk -mtune=arm1176jzf-s -mfpu=vfp -mfloat-abi=hard -O3`, g++ 14.2, 60 objects in 57 min (single core, niced, shared with the live service). `readelf -A`: `Tag_CPU_arch: v6KZ`, `Tag_FP_arch: VFPv2`, hard-float; 0 NEON instructions in `zero-engine-check`. `./tests/zero_tests` -> **173/173**, exit 0 (433 s incl. engine-check below). The panel/LINK/MIDI/app suites were **not** built or run on the board in this step |
| **Pi Zero**: `zero-engine-check --presets` | **real hardware, 81/81 ok** | every engine and preset: finite, peak <= 1.0, non-silent, small DC, decays after note-off, faster than real time. Real-time factor of the 5-voice test phrase on the 1 GHz core (process CPU time, FTZ on, run under `nice 10` next to the live panel daemon, which uses ~18 % CPU): analog/phase/lofi/trio/noise/wheel 44-96x, digital/westcoast/fm6/gfunk 19-68x, ladder 17-18x, drum 14-15x, sine 14x, layered_pcm/padsynth 6-11x, chorus_poly 4-7.5x, fm 5.6-6.3x, physical 3.4-7.3x, **plaits 2.8-6.6x (slowest: `modal_bell` 2.8x)**. These are for the test phrase (max 5 sounding voices), not a worst-case 6-voice load; Plaits has the least headroom |
| **Pi Zero vs host audio** | **real hardware, matches** | the 81 WAVs rendered on the Pi were copied back over the USB link and compared with the host render of the same tree: relative RMS difference < 0.05 % on every file |
| **Real USB audio capture (UAC2 gadget -> host)** | **superseded: done on 2026-12-09, see the first section above** (text below is the 2026-12-08 state) | the Pi is on `g_ether` (no UAC2 gadget) and `no3z` has no passwordless sudo, so the gadget switch could not be performed from this session (no credentials were guessed or reused). Written and tested what can be tested off-board: `scripts/uac2-bench.sh` (g_ether -> ECM+UAC2+MIDI composite gadget with the same MACs/IPv4, dead-man revert timer, runtime only; `bash -n` and `--dry-run` pass; the ConfigFS section itself is **untested**, no root and no `dummy_hcd` on the dev host), `scripts/uac2-capture.sh` (host `arecord` + Pi `aplay` + compare) and `tools/uac2_compare.py` (tested on synthetic captures built from the real Pi WAVs: padded exact copy -> EXACT; 50 lost frames, shifted stream, halved level -> FAIL). Procedure in [USB_GADGET.md](USB_GADGET.md). The 81 Pi WAVs above were rendered on the Pi and transferred over USB **Ethernet**, i.e. **not** captured through the audio gadget. The installed service/daemon was not changed or restarted; this session's build lives in `~/zero-os-deploy/build-test` and `src-test` on the Pi |
| Pitch accuracy (autocorrelation, A2..A5, default patches) | **measured, not asserted** | sine/ladder/gfunk/phase/fm6 within 0.2 c; digital/chorus_poly <= 0.7 c; fm/lofi/layered_pcm/trio/analog <= 5 c; padsynth -5 c (its detune). **Not exact:** `wheel` +15..+38 c, `plaits` +-28 c (crude estimator on plucked sounds), `physical` string model reads 442-445 Hz for 440 (membrane exact, modal inharmonic). Vendored behaviours, no tuning spec in the repo, left unchanged |

Known, deliberately not changed:
- `physical` with DECAY <= ~0.3 keeps ringing after note-off (no release damper in the model) and the voice is
  not reaped; stealing bounds it.
- Two or more drum/Plaits voices draw from process-global RNGs (`rand()`, `stmlib::Random`), so their noise is
  not bit-reproducible across block sizes (single voice is).
- `analog/sync_bass` and `gfunk/soft_chord_stab` carry ~2 % DC (hard sync / folded sounds); the test limit is 3 %.
- `chorus_poly`, `layered_pcm`, `padsynth` now swell their surviving voices over ~200 ms when others end
  (was an instant step); a sustained note still gets louder as other voices end, by design of the 0.9/count
  normalisation.

## 2026-12-08 — standalone profile (Pi Zero as USB host): simulator-tested vs hardware-pending

Executed in this session on the Linux x86_64 dev host (g++ 13.3, CMake 4.4.3):

| Item | Status | Evidence (commands run this session) |
| --- | --- | --- |
| Release build, no ALSA (host default) | **simulator-tested, pass** | `scripts/build.sh Release build` → clean; `scripts/test.sh build` → **31/31 CTest** |
| Release build with ALSA backends | **compile+test pass on host** | `cmake -S . -B build-alsa -DALSA_INCLUDE_DIR=<staged libasound2-dev headers> -DALSA_LIBRARY=/lib/x86_64-linux-gnu/libasound.so.2`, `cmake --build build-alsa` → clean; `ctest --test-dir build-alsa` → **31/31** |
| Tracker discovery parsing (cards/seq/sysfs fixtures) | **simulator-tested, pass** | suite `TrackerDiscovery` (7 cases): fixture `/proc/asound/cards`, `/proc/asound/seq/clients`, sysfs-like tree under `tests/fixtures/`; PCM resolved as `hw:TRACK3R,0` independent of card index; VID:PID cross-check accept/reject |
| ALSA seq caps semantics | **verified on host sequencer** | probe creating READ/WRITE/duplex ports: `(R-e-)`/`(-We-)`/`(RWe-)` in `/proc/asound/seq/clients` (2026-12-08) |
| Reconnect state machine | **simulator-tested, pass** | suite `Reconnect` (5 cases): backoff 1/2/4/8/16 s capped 30 s, never zero delay, counters, all-notes-off latched once |
| Config parser (`/etc/zero-os/zero-os.conf`) | **simulator-tested, pass** | suite `AppConfig` (5 cases); invalid profile/number rejected |
| `scripts/set-profile.sh` dry-run/apply/idempotency/backups | **tested against temp `config.txt` (no root)** | `ctest` `suite_set_profile` → pass: dry-run prints diff and writes nothing; `--apply` writes marked block + `profile=`, creates timestamped `*.bak.zero-os.*` backups of config.txt and cmdline.txt; second run is a no-op; switch back works |
| Standalone daemon runtime (host, ALSA `null` PCM) | **smoke-run on host, not hardware** | `--profile standalone` with no Tracker → counted backoff retries (1 s/2 s/4 s) + clean SIGTERM stop; `--pcm null` session runs in both profiles, exit 0 |
| `zero-usb-diag` / `scripts/diagnose.sh` extensions | **run on host** | profile/OTG role/dr_mode/USB device list/Tracker detection/undervoltage lines print correctly (all "unknown/not found" on x86_64, as expected) |
| **Pi Zero as USB host with a real Tracker** | **NOT tested — hardware-pending** | no Pi Zero / Tracker in this session |
| **Pi Zero OTG data-port VBUS current capability** | **NOT verified — hardware-pending** | no measurement exists in this repo; procedure in docs/USB_HOST.md (inline USB power meter, `vcgencmd get_throttled`, dmesg under-voltage lines) |
| **Tracker accepting power through its USB device port + current draw** | **NOT verified — hardware-pending** | same procedure; until measured, never connect the Tracker's own PSU and the Pi's PSU together |
| dwc2 runtime role switch (ID pin, no reboot) | **cannot be shown — hardware-pending; automatic mode NOT implemented** | repo ships no config.txt overlays; dev host has no `/sys/class/usb_role` or dwc2 (`zero-usb-diag`: `otg_role unknown`, `dwc2_dr_mode unknown`). Explicit profile + reboot remains the only mode |
| ARMv6 hard-float rebuild of the new code | **not run — hardware-pending** | new code is plain C++17 (std::filesystem, no NEON/ARMv7+); must be re-verified with the ARMv6 toolchain (`readelf -A`) on the Pi |

## 2026-12-08 (late night) — live LINK made safe and enabled

Bugs found and fixed in the daemon (all of them were behind `--no-link`, so none ran in production):

1. **Use-after-free on engine swap.** `AlsaAudioBackend` kept rendering the engine pointer it was opened with after a restore replaced it. New `setEngine()`, called by the audio thread's block hook.
2. **Control thread read the live engine** (snapshots, current engine id) while the audio thread could replace it, and the staged restore (`LinkSession`) was shared between threads with no synchronisation. Now: a prepared restore is one heap object handed over by an atomic pointer and handed back the same way (the audio thread never frees); a snapshot read is a request counter the audio thread answers into a preallocated slot; the control thread owns every engine and frees the old one only after the panel thread has adopted the new one (`PanelModel::postEngine` / `adoptedEngine`).
3. **A restore used `panel.adoptExternalEngine()` from the audio thread** (allocating, racing the panel thread). Replaced by the posted-engine handshake.
4. **ThreadSanitizer found a read of the handed-over object after the handoff** in my own first version of `applyStaged`; fixed before it shipped.
5. **No LINK reply ever left the daemon over ALSA.** `AlsaMidiBackend::sendSysEx` built the event without `SND_SEQ_EVENT_LENGTH_VARIABLE`, so the kernel rejected it and the error was ignored. Found by driving the daemon with `zero-link-probe`; now uses `snd_seq_ev_set_sysex` and counts/logs failures.
6. **Restoring the same patch twice silently did nothing.** The endpoint remembered the last applied restore forever and ACKed an identical one without applying it; found on the Pi when a capture / change / restore sequence left the change in place. Now the duplicate window is 4 s (`kRetryWindowMs`); test `SamePatchRestoredAgainLaterIsAppliedAgain`.
7. A snapshot whose engine has more than 127 parameters is refused with an Error frame instead of being truncated (the count is one 7-bit byte). A test checks that no built-in engine exceeds 127.

| Item | Status | Evidence |
| --- | --- | --- |
| LINK handoff between a control thread and an audio-like thread | **simulator-tested** | `Track3rLink.SessionHandoffAcrossRealThreads` (4 engine swaps + snapshot reads), run under **ThreadSanitizer: clean** (`setarch x86_64 -R`, 3 runs) |
| Daemon (ALSA seq, `--pcm null`) driven by `zero-link-probe`, which runs the app's own `zl_core.h` | **host-tested** | ping, capture, change a macro by CC, restore, capture again: the snapshot CRC after the restore equals the first capture and differs from the changed state; `craft:phase` / `craft:analog` restores swap engines and ACK; every run: 0 dropped frames, largest frame 131 bytes |
| Host suites | **pass** | `ctest` 33/33, 253/253 cases in `zero_tests` |
| **Pi Zero (armv6l, native build) driven by `zero-link-probe` over ALSA seq** | **hardware-tested for the Pi side; no Tracker involved** | daemon built on the board from this tree, installed with `--no-link` removed from the `panel.conf` drop-in (backup `panel.conf.bak.*`, previous binaries kept as `zero-os-daemon.prev4` / `.prev5`). On the service engine `chorus_poly`: ping / capture OK; capture, change by CC, restore, capture returns the original snapshot CRC (`b906a0a9`; the changed state was `3af08cfe`); a second restore of the same patch 5 s later, after another change, is applied; `craft:analog` restore swaps engine, ACKs, and restoring the stashed `chorus_poly` snapshot swaps back; frames sent: largest 112 bytes; 0 dropped; service stayed active, no error in the journal |

The Pi-side run used the installed unit as it was on the board (older than the repo's unit: no `--config`), only with `--no-link` removed, so the repo's updated `systemd/zero-os.service` was NOT installed there. Unchanged, and a limit of what this proves: the probe is not a Tracker and USB MIDI transport is not exercised; the panel still reads live engine values from its own thread (a separate known item). A restore frame that sat in the Tracker's USB buffer (reported by the Tracker-side session: the unit holds app frames when nothing reads the port) can arrive late; ZERO-OS applies whatever valid restore arrives.

## 2026-12-08 (night) — `zero_link.tmod` written; LINK frames capped at 192 bytes

| Item | Status | Evidence (commands run this session) |
| --- | --- | --- |
| `tracker/zero-link/` app (capture / restore / ping, F4 port, F5 abort) | **built, host-tested, NOT run on a Tracker** | `tracker/zero-link/build.sh` with the TRACK3R-OS SDK at `c9c80b11` and `arm-none-eabi-g++` 15.3.rel1: `o3m_gen.py verify` passed, 5,328-byte `.tmod`, ABI 1.15, capabilities `0xA0` (`midi_out` + `project_blob`), packer accepted it (no libc, no writable globals) |
| Core against the real ZERO-OS endpoint | **simulator-tested, pass** | suite `ZeroLinkCore` (13 cases): `./build/tests/zero_tests` → **250/250** |
| Real app source through the SDK ABI with a fake host | **simulator-tested, pass** | suite `ZeroLinkApp` (5 cases, `-DZERO_O3M_SDK_DIR=...`): `ctest` → **33/33** |
| Outgoing LINK frames ≤ 199 bytes on the wire | **changed + tested** | `kTxPayloadBytes = 192` (was 256); tests updated (`Track3rLink` frame counts) and a cross-check pins the app's constant to it. The reason (USB-in drops 255+ byte SysEx) comes from the Tracker-side session and is **not measured here** |
| Tracker timing of the app (4 ms per call), real SysEx over USB, first-launch confirm | **NOT verified — hardware-pending** | no Tracker in this session |
| Live LINK in the daemon | **fixed and enabled in the unit, see the next section** | was off and unsafe |

## 2026-12-08 (evening) — TRACK3R-OS review, full-tree verification

- **TRACK3R-OS changes reviewed** (`~/Code/track3r-os`, read-only). `dev`/`main`
  are still at v1.4.1 (`1fedd479`). Branch `feat/OS-APPMIDI-C1` (tag
  `v1.4.2-b1`, 4 commits on 2026-12-08, last `0f2b722e`) implements ABI 1.14
  (app MIDI send + SysEx receive) and ABI 1.15 (per-module project blob), the
  prerequisite listed in [TRACK3R_TMOD_HANDOFF.md](TRACK3R_TMOD_HANDOFF.md).
  Read from commit messages and the spec; the firmware was not built or run
  here, and its own hardware checks are listed there as owed.
  **Superseded later the same day:** `zero_link.tmod` is now written (see the
  section above); the installed service still keeps live LINK off.
- **Verification of the full working tree (commit `397265f`).** Release build:
  31/31 ctest suites, 237/237 cases (x86_64). Debug build with
  `-fsanitize=address,undefined`: 31/31 suites, 237/237 cases, no reports. The Pi Zero runs the commit
  `580b414` panel daemon (`zero-os.service` active, `armv6l`); the standalone
  profile code of `397265f` was not built or run on the board.

## 2026-12-08 (later) — encoder fix, menu navigation, Settings screen

- **Cause analysis.** The knob produces valid quadrature on the Pi: 57 kernel
  edge events (service stopped) replay through `QuadratureDecoder` as 13
  detents, 7 one way and 6 the other. The decisive fault was in the GPIO layer:
  lines requested with the v2 ABI but read with the v1 ioctl (a nonexistent
  macro name selected the v1 branch), so each poll failed with `EINVAL`.
  Found with `strace` on the running daemon; after the fix it shows
  `GPIO_V2_LINE_GET_VALUES_IOCTL ... = 0`, `bits=0x7` at rest. Also fixed:
  inverted KEY polarity, and rotation mapped to Up/Down (which jumps between
  screens on Home). See [PANEL.md](PANEL.md).
- **New:** Home menu (rotate/push/hold), Settings screen (brightness,
  auto-dim, dim level, sleep at minimum brightness, flip, encoder direction) with persistence,
  SSD1306 contrast/power/flip commands, idle timer in `PanelWorker`.
- **Evidence.** Host: 31/31 ctest suites pass (x86_64) on the working tree and
  on a clean HEAD-plus-these-changes snapshot. Pi Zero (ARMv6, native build
  with the generated Makefile): the 32 Panel/PanelHw cases pass on the board
  (`zero_tests --filter Panel`). The new daemon is installed and running
  with `--panel`; the journal shows no GPIO error and `/sys/kernel/debug/gpio`
  shows GPIO4/14/17 held by `zero-os-panel`.
- **Not verified.** Real knob turns and pushes driving the menu after this fix
  (the GPIO reads are verified, the user's confirmation is pending), the contrast/off/flip I2C commands on the physical SSD1306, the
  dim and off timers on real time (unit tests use an injected clock), and
  settings persistence on the board. The other 186 `zero_tests` cases were not
  run on the board in this step. MIDI activity does not reset the idle timer,
  and the home MIDI lamp is still not fed by the daemon.

## 2026-12-08 — Pi Zero service check, ALSA backend fix, OLED screenshots

Executed in this session against the Pi Zero Rev 1.3 (BCM2835) over USB
Ethernet (SSH, no root):

- **Service and audio path (real hardware).** `zero-os.service` was `active`
  with `NRestarts=0`, running `--engine chorus_poly --pcm hw:CARD=Loopback,DEV=0
  --require-alsa --no-link`. A note-on sent through ALSA seq to client 128 and a
  capture of `hw:Loopback,1,0` gave audible output starting at the instant of
  the note, peak 11450/32767 and 0 full-scale samples. This is the ALSA
  Loopback bench, **not** the UAC2 gadget, Audioface or a Tracker.
- **Root cause of the hot audio thread: denormals on the VFP11.** The
  installed daemon's audio thread sat at 70-100 % CPU, mostly kernel time,
  with a loop of `snd_pcm_writei` OK, `EPIPE`, `snd_pcm_prepare` (traced as
  root with a light `strace -p`; the `process()` call alone took ~5 ms of a
  5.8 ms block). After a note, decaying filter/chorus tails reach denormal
  floats and the ARM1176's VFP traps into the kernel's support code. Measured
  on the board with a `chorus_poly` probe (note held 2 s, then released),
  same binary except `-DZERO_DISABLE_FTZ`: **without flush-to-zero 82-87 %
  system CPU and 1187 xruns in 12 s; with it about 0 % CPU and 10 xruns**
  (the 10 are start-up dry events, not investigated). A fresh instance that
  never received a note stayed cheap, which is why the earlier "closing a
  Loopback reader" and strace-based theories were wrong.
- **Fix:** [fp_mode.h](../src/core/fp_mode.h) `enableFlushToZero()` (FPSCR FZ on
  ARM VFP, FTZ/DAZ on x86), called at the start of the ALSA audio thread.
  Test `Dsp.FlushToZeroKillsDenormalsOnlyOnTheCallingThread`. Offline renders
  and the other tools do not call it (they run on a desktop CPU or offline).
- **Unbounded device buffer.** The backend only requested a period size, so
  the Loopback granted `buffer_size 262144` frames (about 6 s, read from
  `hw_params`). A blocking writer can run that far ahead of the sound; the
  resulting MIDI-to-sound latency was **not measured**.
- **Backend change, partly verified.** [alsa_backend.cpp](../src/audio/alsa_backend.cpp)
  now follows the scheme of the rpi-audio host bridge: a bounded buffer (four
  periods), `stop_threshold = boundary` so an underrun never stops the stream,
  silence fill while dry, a counted xrun when the buffer runs dry, a pause plus
  a 50-error limit instead of an unbounded prepare loop, and a best-effort
  `SCHED_FIFO` request for the audio thread (`LimitRTPRIO=20` in the unit).
  Verified on the board with a probe binary (built natively with the Pi's g++,
  not the full tree): `hw_params` reports `buffer_size 1024`. With the
  deployed non-real-time daemon hogging the single core, that probe counted
  about 1.5 dry events per second (29 in 20 s) at 8 % CPU, so a small buffer
  needs real-time scheduling to be usable. The `SCHED_FIFO` path could **not**
  be tested: the deployment user has `RLIMIT_RTPRIO` 0 and no root. 
- **Installed and verified on the board (commit `a476cd6` plus the `dsp.h`
  fix below).** Built natively on the Pi Zero with its own g++ 14 from a
  `git archive` of `HEAD`, installed with `scripts/install.sh` (62 presets,
  the unit with `LimitRTPRIO=20`; the previous unit was backed up as
  `zero-os.service.bak.*`). Checked after starting the service:
  `readelf` of the daemon: `v6KZ`, `VFPv2`, 0 `vmaxnm`/`vminnm` in the
  disassembly; the audio thread runs `SCHED_FIFO` priority 20 (`ps -L`: `FF 20`);
  with the service on `chorus_poly` over the Loopback, the audio thread used
  8 % user and **0 % system CPU** idle and 5 s after three notes (the old
  build: 82-87 % system); a note sent through ALSA seq was captured with peak
  12303/32767, 0 full-scale samples, 0 sample-to-sample jumps above 20000 and
  its first audible sample 40 ms after the note was sent. A 25-note soak ran
  without the service restarting. The daemon's own `xruns=` line was not
  recovered (nothing reached the journal on `systemctl stop`), so a real xrun
  count under load is **not known**. The unit tests on the board
  (`zero_tests`) were still compiling when this was written.
- **Panel enabled on the board.** The service was headless (no `--panel`, I2C
  off, no `i2c`/`gpio` groups) and GPIO14 was held by the serial console.
  After `scripts/enable-panel.sh`, `scripts/free-uart.sh` and a reboot: the
  OLED answers at `0x3C` on `i2c-1`, the daemon runs its panel threads, and
  GPIO4/14/17 are requested by `zero-os-panel`. The picture on the display and
  the encoder's response were not observed by the agent. See
  [PANEL.md](PANEL.md).
- **Defect found by that build: ARMv8 instruction in vendored DaisySP.**
  `third_party/daisysp/Utility/dsp.h` used inline `vmaxnm`/`vminnm` on every
  `__arm__` target; the assembler rejects them for ARMv6 and they would
  fault on an ARM1176. They are now limited to Cortex-M7/ARMv8
  (`ZERO_HAS_VMAXNM`), recorded in THIRD_PARTY.md. The host build never
  showed this because x86 takes the portable branch.
- **OLED font and macro bar.** `[`, `]`, `^`, `_` fell back to the `?` glyph, so
  engine ids such as `chorus_poly` and the macro bars were drawn wrong; the
  macro bar was 12 characters on a 16-column grid and lost its closing
  bracket and the edit marker. The font now covers ASCII 32..95
  (new test `PanelHw.PanelPunctuationHasOwnGlyphs`) and the bar is 5 cells.
  The engine-id title still truncates at 16 columns (`CHORUS_POLY MACR`).
- **Graphical OLED view.** New `drawPanel()` and framebuffer primitives
  replace the text rendering on the panel worker (header band, voice pips,
  meters, macro sliders, scrollable lists). Tests: `PanelHw.GraphicsPrimitivesClipAndDraw`
  and `PanelHw.GraphicalViewRendersEveryScreenInsideTheFrame` (every screen and
  telemetry scenario non-blank, distinct, drawn without out-of-frame access
  under ASan). Not shown on a physical OLED.
- **New tool `zero-oled-shot`** ([tools/oled_shot.cpp](../tools/oled_shot.cpp))
  draws panel screens through `PanelModel` and the real `Ssd1306Display`
  framebuffer into PNGs ([docs/images](images/)). **Simulator renders; no
  physical OLED was photographed or driven.** The Tracker screenshots in the
  README come from the TRACK3R-OS simulator (`o3sim`, MODULES screen and the
  MIDI Monitor app); the `zero-link.tmod` app does not exist yet.
- **Host evidence (Linux x86_64, g++ 13.3).** Release build: 27/27 CTest.
  ASan + UBSan build: 27/27 CTest, 205/205 unit cases. Neither includes the
  ALSA backend (no libasound-dev on this host).


## Raspberry Pi Zero deployment review

- The deployment entry point installs six command-line programs including the
  daemon, 53 factory presets and the USB, panel and diagnostic
  scripts. The systemd unit uses a dedicated account and requires ALSA.
  The USB Ethernet bench can use the ALSA Loopback PCM while keeping SSH
  available for deployment. [Installation](INSTALLATION.md).
- *(Resolved 2026-12-08, see the LINK section at the top.)* The installed unit
  used to disable live TRACK3R LINK snapshots: the ALSA backend retained the
  original engine pointer after a LINK restore swapped the active engine, and
  the polling path read the active engine while the audio thread could replace
  it. Both are fixed; the unit now starts with LINK on. [Daemon](../src/app/daemon_main.cpp),
  [ALSA backend](../src/audio/alsa_backend.cpp).
- The installed unit runs headless. The panel and MIDI loop currently
  share a single-producer queue, and the panel reads live engine state
  from its own thread. The GPIO/OLED test on the wired panel follows the
  command and state ownership fixes. The dynamic Tracker editor and
  packaged `zero-link.tmod` remain implementation handoffs.
  [MIDI queue](../src/core/midi_event_queue.h),
  [Tracker editor handoff](TRACK3R_LIVE_EDITOR_HANDOFF.md).
- The OLED handoff specifies navigation, live voice counts, render timing
  and display diagnostics over a coherent audio-thread snapshot.
  [OLED navigation and performance](OLED_NAVIGATION_HANDOFF.md).
  Acceptance step 1 done (host, this session): `PanelTelemetry` snapshot +
  8 scripted scenarios (`src/ui/panel_telemetry.h`), Home audio-status cue
  and a navigable Performance screen (overview + details, reset with
  confirmation) in `PanelModel`, telemetry-driven redraw in `PanelWorker`,
  and a `t`-key scripted sequence in `zero-panel-sim`. The sustained-chord
  scenario reproduces the handoff's reference 16x8 frame exactly; all 8
  scenarios verified to fit 16x8 in `suite_panel` (4 new cases, 17/17
  Panel+PanelHw pass). Simulator evidence only — no Pi Zero available.
  Host evidence this session: Release build 25/25 CTest (176 unit cases),
  ASan/UBSan build 17/17 Panel+PanelHw cases and a clean scripted sim run.
- The deployment snapshot includes FM6, for 16 engines and 53 presets.
  Linux x86_64 Release with ALSA passed 24 CTest entries. The ARM build used
  the Raspberry Pi OS sysroot. `readelf` reported ELF32 ARM, v6KZ, VFPv2
  and the hard-float calling convention. The original Pi Zero Rev 1.3 ran
  all 172 unit cases successfully. The three FM6 factory phrase renders
  peaked at 0.5052, 0.5910 and 0.3989 on the board after the FM6 gain update.
- The verified executables, presets and installer are staged under
  `~/zero-os-deploy` on the board. The global systemd activation requires
  root. The live ALSA signal test and the physical Audioface and OLED
  tests are separate from the on-board offline renders above.

Last updated: 2026-12-08, original synth engines pass — chorus_poly,
ladder_mono, layered_pcm, padsynth (host: Ubuntu 24.04 x86_64, g++ 13.3,
CMake 4.4.3)

## Current state (per docs/SYNTH_AND_INSTRUMENT_ENGINES_HANDOFF.md §1–4)

Fifteen engines registered in `EngineRegistry`: `sine`, `westcoast`, `fm`,
`digital`, `gfunk`, the six Felucca-Engines (MIT) ports (`analog`, `phase`,
`lofi`, `trio`, `noise`, `wheel`), and four **original** synth engines:
**`chorus_poly`**, **`ladder_mono`**, **`layered_pcm`**, **`padsynth`**. All
host builds and tests below were executed in this session.

### Original synth engines (this pass) — all DSP original, MIT

- **`chorus_poly`** (`src/engines/chorus_poly_engine.*`): 6-voice Juno-style
  poly. Per voice: polyBLEP saw + PWM pulse + octave-down sub, amp ADSR +
  filter ADSR into a resonant SVF low-pass, equal-power pan by slot.
  Stereo chorus on the voice sum: two LFO-modulated delay taps (25 ms
  center, 6 ms depth, 0.6/0.8 Hz) with a 200 Hz high-pass on the wet path;
  CHORUS 0 is a centered dry mode. Adaptive per-sample voice gain (sum peaks
  near 0.9 at any polyphony). Macros CC 21..24 = CUTOFF / PWM / CHORUS /
  RELEASE (live smoothers).
- **`ladder_mono`** (`src/engines/ladder_mono_engine.*`): mono, 2 band-limited
  oscs + detuned third (DETUNE wave) + sub, portamento with continuous phase
  through legato, last-note priority stack, driven (tanh) mixer into a
  4-pole one-pole-cascade ladder with bounded feedback (res ≤ 0.95) and
  passband compensation; filter contour + keyboard tracking. CC 1 vibrato
  (delayed, ±0.5 st), bend ±2 st preserved. Macros 21..24 = CUTOFF / RESO /
  DRIVE / GLIDE.
- **`layered_pcm`** (`src/engines/layered_pcm_engine.*`): 6 voices × 2 tones.
  Eight original loop tables (2048 samples, additive/band-shaped noise,
  splitmix32-seeded, peak-normalized) generated once at initialize: STR LO,
  STR HI, VOW A, VOW O, BELL, MALLET, SYN PLS, AIR. Per tone: table, cents
  offset, gain, one-pole LP, pan; tone B has soft-faded key and velocity
  ranges. Linear-interpolated loop reader. Macros 21..24 = BALANCE / BRIGHT /
  ATTACK / RELEASE.
- **`padsynth`** (`src/engines/padsynth_engine.*`): 4-voice spectral pads.
  Two seeded band-limited loop tables per patch (harmonic amplitudes =
  rolloff curve × smoothed seeded spread, inverse DFT; PADsynth-style method,
  original code); live MORPH crossfades the two table reads; SPREAD detunes
  the L/R readers (±cents). Table rebuilds happen only in
  initialize/setParameter (control thread). Macros 21..24 = MORPH / BRIGHT /
  SPREAD / RELEASE.
- Factory banks (4 original patches each): `presets/chorus_poly/`
  (Midnight Ensemble, Amber Comp, Soft Focus, Polar Keys),
  `presets/ladder_mono/` (Rubber Pocket, Chrome Line, Low Beam, Hot
  Contour), `presets/layered_pcm/` (Orbital Choir, Metro Strings, Prism
  Keys, Soft Relay), `presets/padsynth/` (Tape Horizon, Glass Weather, Tide
  Choir, Afterlight). `scripts/render-synth-demo.sh` → `samples/synth/`
  (50 WAVs: plain / velocity / macro sweeps per patch + ladder bass phrase
  and legato lead; worst peak 0.693, **0 rail samples**).
- Tests (`suite_synthengines`, 11 cases): registration, render+release to
  silence, block-size independence (64 vs 256), CC 21..24 on all four with
  finite bounded sweeps, chorus dry-correlation 1.0 vs wet 0.53 + mono
  fold-down energy, ladder glide (mid-glide freq below target) and
  last-note priority return, ladder max-resonance+drive bounded at note
  108, layered_pcm tone-B key/velocity ranges (energy 82 → 2.7 when
  out of range), padsynth seeded bit-identical renders + audible morph,
  A4 pitch on chorus_poly/ladder_mono, 6-voice cap + panic clears chorus
  tails, and all 16 bank presets render with engine-id validation.
- Evidence (host x86_64, this session): Release build (no ALSA on this
  host) **23/23 CTest, 157/157 unit cases**; strict ASan/UBSan build
  **23/23, 157/157**.
- Pending per the handoff: §5 vector wavetable voice (after the four banks),
  §6 instruments (winds, bowed, pulsar, stochastic, hammered, soundfont);
  board (Pi Zero) voice-count/latency measurements still pending hardware.

## Previous state (per docs/FM1_ENGINE_EXPANSION_HANDOFF.md)

Eleven engines registered in `EngineRegistry`: `sine`, `westcoast` (display
name **COMPLEX OSCILLATOR**, id unchanged), `fm`, `digital`, `gfunk`, and the
Felucca-Engines (MIT) ports **`analog`**, **`phase`**, **`lofi`**, **`trio`**,
**`noise`** and **`wheel`**. All host builds and tests below were executed in
this session.

### FM-1 expansion: LOFI + TRIO + NOISE + WHEEL (this pass)

- Vendored the remaining four engine sources from the pinned
  `hugelton/Felucca-Engines` @ `9a304aac5b2c29b14f38b8c7777f2dea5531bb92`
  (`eng_lofi.c`, `eng_trio.c`, `eng_noise.c`, `eng_wheel.c`) into
  `third_party/felucca-engines/src/`. Upstream `tests/run.sh` at that commit
  reproduced **122/122 golden renders** with strict ASan/UBSan at
  44.1/48/96 kHz on this host before vendoring.
- **WHEEL instance-local adaptation** (attributed, per the handoff): upstream's
  file-scope `drw_t[NPART]` / `drw_v[NPART][NVOICE]` and `t - trk` part lookup
  moved into each instance's `track_t` via the new
  `third_party/felucca-engines/src/eng_wheel_state.h`; vendored `eng_wheel.c`
  uses `t->wheel` / `t->wheel_v[vi]`. Verified **bit-identical** to the upstream
  golden `wheel/*` hashes with an equivalent single-part host. No DSP change.
- Bridge (`felucca_bridge.c`) now hosts all six engines in one TU
  (`FE_ENGINE_LOFI/TRIO/NOISE/WHEEL`), wires the upstream **`amp` hook**
  (LOFI's stepped 4-bit envelope replaces the ADSR curve and ends the voice),
  and exposes `fe_edit_fmt` / `fe_edit_is_enum` / `fe_edit_names` /
  `fe_engine_name` so the panel/presets get the upstream labels and enum value
  names (note: upstream name arrays are not 0-terminated; count is
  `max-min+1`). `fe_select_engine` loads the selected engine's own EDIT
  defaults (each ZERO-OS engine id owns a dedicated instance).
- Adapter (`felucca_port_engine.cpp`): per-engine macro targets CC 21..24 —
  lofi TONE/CRSH/SWP/VIB, trio CUT/RES/DTN/WAVE, noise FREQ/RES/COLR/DRFT,
  wheel REG/PERC/DRV/ROTR — with the same one-canonical-value aliasing as
  ANALOG/PHASE; enum params declared `Enumerated` with upstream value names;
  categories: lofi/trio Chiptune, noise/wheel Other. Registered as `lofi`,
  `trio`, `noise`, `wheel`.
- Tests (`suite_felucca_six`, 9 cases): registration/metadata, render+release
  all four, 32-frame quantum equivalence at 32/64/128/256 + non-quantum 100,
  two-instance isolation (wheel registrations, noise modes),
  **NOISE deterministic seeded renders** (bit-identical across fresh
  instances), **WHEEL percussion single-trigger** (legato second note adds no
  re-strike), **LOFI stepped-envelope decay** (>100x late-window energy drop),
  macro CC 21..24 on all six engines, worst-case 8-voice chord **zero rails**,
  high-note stability, TRIO A4 pitch (440 Hz), and the 10-patch bank rendering
  with energy + engine-id validation.
- Original presets: `presets/lofi/` (Chip Bass, Broken Lead — ARP off),
  `presets/trio/` (Funk Brass, Sync Bass, Ring Lead), `presets/noise/`
  (Dust Hit, Metal Buzz), `presets/wheel/` (Dry Organ, Funk Comping, Rotary
  Gospel). `scripts/render-ports-demo.sh` renders all 15 port patches (plain /
  velocity / macro sweep) to `samples/ports/` — 45 WAVs, worst peak 0.887,
  **0 rail samples**.
- OLED Engine/Preset list viewport fixed (the first integration item of the
  handoff): the 6-row window now scrolls to keep the cursor visible, with
  `^`/`v` scroll indicators on the header (`PanelModel::renderLines`,
  `Panel.EngineListViewportFollowsCursor`).
- Evidence (host x86_64, this session): Release build (no ALSA on this host)
  **22/22 CTest, 146/146 unit cases**; strict ASan/UBSan build **22/22,
  146/146**; daemon offline smoke render with `wheel` OK (peak 0.496, 0 clips);
  cross-engine preset rejection verified.
- Pending per the handoff: FM6, PHYSICAL, Plaits models, drum/sample/ambient
  banks (license audits); Pi Zero real-time measurements.

## Previous state (per docs/FM1_ENGINE_PORTS_HANDOFF.md)

Seven engines registered in `EngineRegistry`: `sine`, `westcoast` (display
name **COMPLEX OSCILLATOR**, id unchanged), `fm`, `digital`, `gfunk`, and the
Felucca-Engines (MIT) ports **`analog`** and **`phase`**. All host builds and
tests below were executed in this session.

### FM-1 ports: ANALOG + PHASE (this pass)

- Vendored `hugelton/Felucca-Engines` @ `9a304aac5b2c29b14f38b8c7777f2dea5531bb92`
  (MIT) into `third_party/felucca-engines/` — `felucca_engine.h`, `dsp.c`,
  `eng_analog.c`, `eng_phase.c`, the table generator, and the pregenerated
  44.1 kHz `fe_tables_44100.h`. Upstream baseline reproduced on the review
  host before vendoring: all **122/122 golden renders** match
  `tests/golden.txt`, strict ASan/UBSan clean at 44.1/48/96 kHz
  (`sh tests/run.sh`). Recorded in `THIRD_PARTY.md`.
- Narrow C99 bridge `src/engines/felucca/felucca_bridge.c` (one TU, includes
  the upstream sources in the required order; fully instance-local state —
  the vendored sources only use the `track_t* t` passed in, no file-scope
  current-instance pointer, so two instances can be prepared/played
  independently) +
  C++17 `SynthEngine` adapter `felucca_port_engine.*`. Engines are fixed
  44.1 kHz (the vendored tables); `initialize()` rejects other rates.
  Arbitrary caller blocks are buffered to the upstream 32-frame quantum, so
  output is sample-identical at 32/64/100/128/256 (`Felucca.BlockSizesMatchQuantum`).
  Per-chunk fixed-point gain normalization keeps the voice sum near 0.9 peak
  at any polyphony, block-size independent; worst-case 8-voice chord has
  **zero** rail samples (`Felucca.WorstCaseChordNoRails`).
- Parameter map: ids 1..8 = upstream EDIT E0..E7, 9..12 = ATK/DEC/SUS/REL,
  13 = FTYPE (analog LP/BP/HP), 14 = VOLUME; CC 21..24 alias CUT/RES/DRV/MIX
  (analog) and DCW/FOLD/WAVE2/DTN (phase). Registered as `analog` / `phase`;
  selectable via daemon, panel and `zero-render-preset`; presets validated
  by engine id as everywhere else.
- Tests (`suite_felucca`, 12 cases): registration, render+release, two-instance
  isolation vs isolated references, block-size equivalence, A440 + bend
  ±2 st at center/endpoints, velocity, panic, macro CCs, macro sweeps finite,
  worst-case chord rails, high-note stability, preset round-trip + engine-id
  validation, and the six factory patches render with energy.
- Original presets: `presets/analog/` (Warm Stab, PWM Brass, Sync Bass),
  `presets/phase/` (Glass Keys, Moving Lead, Metal Stab).
  `scripts/render-ports-demo.sh` renders all (plain / velocity / macro
  sweep) to `samples/ports/`; latest host run peaks ≤ 0.65, no clips.
- Bridge passes a strict ASan+UBSan probe (chords, param sweeps, note off,
  panic, 100-frame non-quantum blocks, two live instances).
- Per `docs/FM1_ENGINE_PORTS_HANDOFF.md` §1: the G-funk `gfunk` voice covers
  mono lead/bass, so ANALOG ships as a **second analog engine** because it
  adds distinct sounds (hard sync, sub, multimode SVF, PWM) plus a measured
  8-voice poly mode; PHASE adds phase distortion + wavefolding distinct from
  the existing wavetable/wavefolder engines. FM6 / PHYSICAL / WHEEL etc.
  remain pending (license audits in the handoff).

### FM-1 next-ports review fixes (per docs/FM1_NEXT_PORTS_HANDOFF.md §1)

- **Macro aliases unified.** CC 21..24, panel, preset and renderer writes all
  funnel through `FeluccaPortEngine::setParameter`, which keeps the macro id
  and its EDIT target at one canonical normalized value (both directions).
  Macro descriptor defaults now mirror the aliased EDIT default. A v1 preset
  containing both ids of a pair resolves in favor of the EDIT target:
  `loadPresetIntoEngine` applies parameters in descending id order so the
  lower, canonical id wins (shipped patches unaffected — they store equal
  values on both sides). Covered by `Felucca.MacroAliasOneCanonicalValue`,
  `Felucca.MacroAliasPresetConflictEditWins`, `Felucca.MacroWriteChangesOutput`.
- **DEC is audible.** The bridge decay stage now uses the declared control:
  `blocks = 1 + DEC*4` per 32-frame block toward sustain (same convention as
  ATK/REL: higher = longer). `Felucca.DecayControlIsAudible` renders the same
  held note at DEC 0 vs 1 and checks the late-window energy differs by >100x.
- **One validated preset loader.** `zero-render-preset` and the panel now
  call `loadPresetIntoEngine` (engine-id check before any parameter is
  applied), same as the daemon. Probe: `--engine analog --preset
  presets/phase/glass_keys.json` is rejected (exit 1); a matching preset
  renders (peak 0.5182, no clips).
- **Real-time thread ownership.** The daemon block hook drains into a
  `std::vector` reserved before the audio worker starts (no per-block
  allocation); the panel no longer holds a direct write path to the live
  engine — with `PanelModel::setCommandSink` installed (daemon), macro edits
  are pushed as CC 21..24 into the `MidiEventQueue` and preset loads through
  a lock-free single-slot channel drained by the block hook, so all engine
  writes happen on the audio thread. The bridge's file-scope `fe_cur` /
  `trk` macro is removed (the vendored sources never referenced it).
  Host integration test: `Panel.CommandSinkRoutesWritesThroughHostPath`.
- Evidence (host x86_64, this session): Release build (no ALSA on this host)
  **120/120 unit cases, 20/20 CTest**; strict ASan/UBSan build **120/120**;
  daemon offline smoke render OK (peak 0.484, 0 clips).

### TRACK3R LINK endpoint (per docs/TRACK3R_TMOD_HANDOFF.md step 2 and docs/TRACK3R_LIVE_EDITOR_HANDOFF.md step 1)

- New module `src/link/track3r_link.{h,cpp}` implements the minimal slice of
  `docs/TRACK3R_LINK_PROTOCOL.md` at **wire format v2**: `F0 7D 'Z' 'L'
  <type> <seq> … F7` framing where every byte is 7-bit, ≤256 B/frame; the
  seq byte packs the fragment index in bits 0–5 and the last-fragment flag
  in bit 6 (bit 7 reserved, rejected). This fixes the v1 bug where the
  0x80 flag was stripped by the MIDI parser, so single-frame messages
  decoded in `LinkDecoder` directly but never survived `MidiParser`.
  Fragmented reassembly is bounded at 4 KB and validates fragment order;
  the snapshot schema version (1) is independent of the wire version (2).
  Implements versioned snapshot codec (engine id + patch name + normalized
  params by stable id), HELLO discovery, bounded STATE_DUMP read,
  STATE_DUMP restore, ACK (0x0C, sent only after the staged restore is
  applied at a render boundary) and ERROR with codes 0x01..0x06.
- `LinkSession` ties the endpoint to the registry: restores are validated and
  staged on the control thread (a snapshot targeting another engine is fully
  prepared there — create + initialize + apply), `applyStaged()` at the
  boundary either swaps the prepared engine or applies parameters in place;
  malformed/unknown-engine restores leave the current patch intact and a
  retried identical restore is ACKed without re-applying.
- Daemon wiring (ALSA branch): SysEx from the MIDI poll is handled on the
  control thread and replies go out via the new `MidiBackend::sendSysEx`
  (ALSA sequencer broadcast port, duplex open); the block hook applies staged
  restores at block boundaries; swapped-out engines are deleted on the poll
  thread; ACK is sent after the swap.
- Evidence (host x86_64, this session): Release and strict ASan/UBSan builds
  both **161/161 unit cases**, including 18 `Track3rLink` cases (round-trip,
  fragmentation incl. byte-wise, invalid/truncated/oversized, reserved
  seq-bit-7 rejection, out-of-order fragment drop, fragment-count and
  reassembly bounds, snapshot codec, discovery + version mismatch, bounded
  read, restore stage/ack, reject paths, idempotent duplicate, interrupted
  transfer, same-engine and cross-engine session applies, live snapshot
  read, and the MidiParser → LinkDecoder byte path for single-frame and
  fragmented transfers with interleaved clock bytes).
- Not done here: the ALSA-branch glue compiles only with libasound (absent on
  this host) — verify with a Pi/ALSA build; TRACK3R-OS host capabilities
  (OS-APPMIDI, project blob) and the `zero-link.tmod` app remain pending per
  the handoff; hardware two-route verification pending (no Pi/Audioface here).

### Plaits models + drum kit (per docs/FM1_ENGINE_EXPANSION_HANDOFF.md §2)

- New engine `plaits` with models STRING / MODAL / PARTICLE: vendored MIT
  Plaits DSP subset (eurorack @ `f4cfa769` + stmlib @ `e3bd7c9`) into
  `third_party/plaits/`. Upstream `voice.cc` (16-engine wrapper + full
  resources) NOT used; original adapter `src/engines/plaits_engine.{h,cpp}`
  drives the engines directly, 12-sample blocks buffered, per-voice arenas,
  6 voices, 44.1 kHz (vendored dsp.h switched to 44.1 kHz, attributed), ids
  base 0x30000, macros 21..24 alias TIMBRE/MORPH/HARMONICS/DECAY. Only the two
  needed LUTs extracted from resources.cc; built with -DTEST (portable stmlib
  host path). Typed engine holder because plaits::Engine's dtor is non-virtual
  (ASan-verified). 3 presets in `presets/plaits/`.
- New engine `drum`: DaisySP MIT drums (analog bass/snare/hi-hat) vendored
  into `third_party/daisysp/`, original adapter `src/engines/drum_engine.{h,cpp}`;
  note-mapped kit, 6 voices, 8..96 kHz, ids base 0x40000, reaping below
  -54 dBFS. 3 presets in `presets/drum/`.
- AMB-1 (fm1-amb, MPL-2.0) auditioned, NOT ported: its API is generative
  (`en_play` garden), no per-note voice — does not fit SynthEngine; documented
  in THIRD_PARTY.md.
- Evidence (host x86_64, this session): Release and strict ASan/UBSan builds
  **202/202 unit cases, 27/27 ctest**, including suites `Plaits` (7) and
  `Drum` (7). Engine count now 18.
- Not done here: ARMv6 cross-build + Pi Zero block-time/voice-cap
  measurements for the new engines (float Plaits is the heaviest — measure
  first); more Plaits models (swarm/chord need the big resource tables);
  sampler/granular still original-work TODO.

### PHYSICAL engine (per docs/FM1_NEXT_PORTS_HANDOFF.md §3)

- New engine `physical` registered in the EngineRegistry. DSP: MIT
  `phys_dsp.c` (DaisySP resonator/membrane/string, fixed-point port)
  vendored unmodified from hugelton/Felucca @ `a099e112` into
  `third_party/phys-dsp/`; the GPL-3.0-only `eng_phys.c` glue was NOT
  vendored. The file is self-contained (own polynomials, no external tables).
  Provenance in `THIRD_PARTY.md`.
- Original bridge `src/engines/physical/phys_bridge.c` + engine
  `src/engines/physical_engine.{h,cpp}`: models MODAL / MEMB / STRING, 6
  voices, 44.1 kHz only, 32-sample blocks buffered for arbitrary block sizes,
  instance-local per-voice state, voices reaped below -84 dBFS for ~23 ms.
  Parameter ids base 0x20000; macros 21..24 alias BRIGHTNESS / DECAY /
  STRUCTURE / STRIKE. DECAY is inverted against the DSP's mode-Q parameter
  (DECAY 1 = fast decay).
- 3 original factory presets in `presets/physical/` (Modal Tine, Kalimba,
  Bright Mallet).
- Evidence (host x86_64, this session): Release and strict ASan/UBSan builds
  **187/187 unit cases, 25/25 ctest**, including 10 `Physical` cases (all
  models sound, pitch octave ratio via autocorrelation, strike-to-silence
  with voice reaping, velocity-to-timbre, decay extremes, fast retrigger,
  panic, two-instance isolation, block-size independence, bounded 6-voice
  chord, macro aliases, preset load+render). WAV smoke render of Modal Tine:
  peak -8.49 dBFS, no clipping.
- Not done here: ARMv6 cross-build and Pi Zero block-time measurements;
  muted-string presets beyond the STRING model check.

### FM6 engine (per docs/FM1_NEXT_PORTS_HANDOFF.md §2)

- New engine `fm6` (6-operator FM) registered in the EngineRegistry. Core:
  Apache-2.0 `fm6_core.c` (msfa C port) vendored unmodified from
  hugelton/Felucca @ `a099e112` into `third_party/fm6-core/`; the GPL-3.0-only
  `eng_fm6.c` glue and `tools/gen_tables.py` were NOT vendored — tables come
  from our original MIT generator `tools/gen_fm6_tables.py`
  (`third_party/fm6-core/fm6_tables_44100.h`, msfa start-up formulas at
  44.1 kHz) and the SINE table is the vendored MIT Felucca-Engines one.
  Provenance recorded in `THIRD_PARTY.md`.
- Original bridge `src/engines/fm6/fm6_bridge.c` + engine
  `src/engines/fm6_engine.{h,cpp}`: instance-local state (preparable
  off-thread), 32-frame quantum buffered for arbitrary block sizes,
  6 voices, 44.1 kHz only, 60 parameter descriptors with stable ids at base
  0x10000 (above 65535, for the 32-bit LINK ParameterId), macros 21..24
  alias OP1 RATIO/LEVEL, FEEDBACK, LFO DEPTH. Default patch fixed to pitch
  env level 50 (PENV_TAB[0] = -128 would be four octaves down).
- 3 original factory presets in `presets/fm6/` (Electric Piano, Inharmonic
  Bell, Percussive Bass; algorithm 32 = all carriers).
- Evidence (host x86_64, this session): Release and strict ASan/UBSan builds
  **172/172 unit cases, 24/24 ctest**, including 11 `Fm6` cases (A440 pitch,
  +2 st bend, release, CC64 sustain, panic, two-instance independence,
  block-size independence, bounded 6-voice chord, macro aliases, presets).
- Not done here: ARMv6 cross-build and Pi Zero block-time/voice-cap
  measurements; DX7 SysEx import (follows native patches); PHYSICAL port
  (next per the handoff).

## G-funk pass (previous, per docs/GFUNK_HANDOFF.md)

Seven engines registered: `sine`, `westcoast`, `fm`, `digital`, `gfunk` (plus
the ports above). Highlights: audible daemon smoke render (peak + release
verified), preset engine-id validation, bounded lock-free MIDI queue applied
at block boundaries, `--pcm` option with recoverable ALSA-open retries,
panic on device disconnect/overflow, per-voice FM feedback, per-sample
smoothing, Digital declared mono with band-pass formants, SINE 1/8 per-voice
gain, zero rail samples on max-chord renders for all engines, six G-funk
presets in `presets/gfunk/` rendered by `scripts/render-gfunk-demo.sh`
(mix peak 0.855), composite USB gadget script (MIDI + UAC2), systemd unit
running the daemon. Details in CHANGELOG 0.3.0.

### Build & test evidence (this session, host x86_64)

- `scripts/build.sh Release build` → clean build (warnings only, pre-existing
  `-Wmissing-field-initializers` on enumerated params).
- `scripts/test.sh build` → **19/19 CTest suites, 102/102 unit cases pass.**
- `scripts/build.sh Debug build-asan` + `ctest --test-dir build-asan` →
  **19/19 pass** under AddressSanitizer, no leaks/overflows in engine paths.
- ALSA is **not** compiled on this host (runtime `libasound.so.2` present but
  no `alsa/asoundlib.h` dev headers), so `ZERO_HAS_ALSA` is OFF here; the
  ALSA backend code is compile-guarded and was previously verified against a
  staged sysroot. It must be re-verified on the Pi or a host with
  `libasound2-dev`.

### Section 1 — baseline restored

- Full suite re-run green; the previously failing
  `WestCoast.VelocityChangesTimbre` now passes (HF-ratio metric, 500 Hz
  one-pole high-pass, independent engine per velocity).
- `OnePoleSmoother::reset()` now sets **both** value and target, so a patch
  load starts settled (`Smoother.ResetSettlesValueAndTarget`).
- FM: each voice has its own feedback history; macro smoothers advance
  **per sample** (block-size independent); per-voice source gain 0.22 so a
  4-voice chord stays ≤ 0.88; new SUSTAIN param (id 16) lets held chords
  sustain when the patch asks (`Fm.HeldChordSustainsWhenPatchAsks`).
- Digital: declared **mono** (`maxVoices = 1` — one phase/envelope/filter
  bank); formants are real SVF **band-pass** resonators with bounded summed
  gain; DECAY documented and tested as applied on the **next trigger**
  (`Digital.DecayAppliesOnNextTriggerNotLive`, vowel spectra tested at notes
  36 and 84).
- SINE: per-voice gain 1/8 so a max 8-voice chord stays below full scale.
- New regression `Engines.RailCountNearZeroAllEngines`: 2 s max-chord render
  per engine, **zero** samples at the 16-bit rails (was 54,190/176,400 for
  FM before the gain fix).
- `WestCoast.BlockSizeIndependentRender`: identical output at block 64 vs 256.
- CC 21..24 verified end-to-end on westcoast, fm, digital **and** gfunk
  (`*AllFourMacroCCsMapped`).
- Presets: `loadPresetIntoEngine()` validates the preset's engine id before
  applying numeric ids (`Engines.PresetEngineIdValidatedBeforeApply`), so
  switching between engines that reuse ids (e.g. 21..24) can't scramble a
  patch. Legacy v1 presets load unchanged.
- Daemon offline smoke is **audible**: `zero-os-daemon --engine westcoast
  --seconds 2 --out /tmp/smoke.wav` → exit 0, peak 0.546, 88,200 frames,
  0 clips, release tail RMS 0.000 (verified by parsing the WAV). The note is
  scheduled at frame 0 via the new events-aware `renderToFile()` overload, so
  it fires *after* engine initialization (the old silent-render bug).
  `OfflineBackend.ScheduledEventsProduceAudibleNoteAndRelease` covers it.
- Daemon: `--pcm <device>` option; ALSA open failure is a recoverable device
  error (30 retries × 2 s, then offline fallback); MIDI moves through a
  bounded lock-free `MidiEventQueue` (1024) drained by the audio worker at
  block boundaries via the ALSA backend's block hook; queue overflow latches
  and triggers All Sound Off so a dropped Note Off can't sustain a note;
  unrecoverable PCM errors panic the engine before exit (`MidiQueue.*`,
  ALSA path compile-guarded).

### Section 2 — G-funk bank shipped

- New engine **`gfunk`** (`src/engines/gfunk_engine.*`, mono): portamento with
  continuous phase through legato, last-note priority stack, delayed vibrato,
  sub-octave mix, resonant low-pass with envelope amount, tanh-bounded output.
  Macros 21..24 = GLIDE / VIBRATO / BRIGHT / RELEASE (the OLED lead defaults).
  Tests: glide time identical across block sizes 64/256 and settling at the
  target note, pitch bend at center/+8191/−8192 (±2 st), last-note priority
  with legato return, retrigger, panic, quick patch changes, velocity→level,
  CC 21..24 (`suite_gfunk`, 8 cases).
- Six versioned JSON patches in `presets/gfunk/`: **Glide Whistle**,
  **Cruise Bass**, **Rubber Bass** (gfunk), **Electric Keys**, **Soft Chord
  Stab** (fm), **Vowel Hook** (digital). All render with energy and release
  (`Gfunk.GfunkBankPresetsRenderAndRelease`).
- Reproducible renders: `scripts/render-gfunk-demo.sh build` → 19 WAVs in
  `samples/gfunk/` (each patch plain / `--velocity-sweep` / `--macro-sweep`,
  plus `groove_lead.wav` (legato overlaps + velocity + macro sweep),
  `groove_bass.wav`, and `groove_mix.wav` via the new `zero-mix-wav` tool).
  Latest host run: all peaks ≤ 0.88 (−1.1 dBFS), mix peak 0.855, no clips.
  `zero-render-preset` gained `--legato` for overlapping-note phrases.
- OLED: the panel's macro page shows the active engine's IDs 21..24 with
  real labels/values (gfunk: GLIDE/VIBRATO/BRIGHT/RELEASE); five-button and
  EC11 layouts share the same menu model (`docs/PANEL.md`, `docs/MACROS_AND_CONTROLS.md`).

### Section 3 — Tracker path (code done, hardware pending)

- `scripts/setup-usb-gadget.sh` now builds the **composite** gadget:
  `midi.usb0` (f_midi) + `uac2.usb0` (f_uac2, p_chmask=0x3, p_srate=44100,
  p_ssize=2) linked into `configs/c.1`, bound to the first UDC.
- `scripts/install.sh` installs `zero-os-daemon` (plus render tools) and the
  factory presets to `/opt/zero-os/share/zero-os/presets`.
- `systemd/zero-os.service` now runs the daemon
  (`--engine westcoast --pcm ${ZERO_PCM}`, overridable via
  `/etc/zero-os/zero-os.env`) instead of the offline smoke placeholder.
- Daemon changes above (queue, block-boundary application, recoverable audio
  errors, panic on disconnect) implement the appliance-mode requirements.

## Tested on real hardware

**Nothing yet.** No Raspberry Pi Zero / Audioface was available in this
session. Pending physical steps (exact commands):

1. ARMv6 cross-build: `arm-linux-gnueabihf-g++ -march=armv6zk -mfpu=vfp
   -mfloat-abi=hard`; verify with `readelf -A` (no NEON/ARMv7+).
2. On the Pi: `sudo scripts/setup-usb-gadget.sh`, reboot, verify
   `lsusb -t` shows the composite gadget and `aconnect -l` lists the MIDI port.
3. `sudo scripts/install.sh && sudo systemctl start zero-os.service`; check
   `journalctl -u zero-os` for the negotiated PCM (expect 44,100 Hz stereo
   S16_LE on the gadget).
4. Tracker (Audioface host): TRACK3R-OS AUDIO mode with Return enabled;
   Tracker MIDI out → Audioface → ZERO-OS; ZERO-OS playback → UAC2 capture →
   Tracker USB RETURN. Send a repeatable phrase; measure pitch, CC21..24
   response, callback load, clipping, latency, xruns; test unplug/replug and
   cold boot. Record results here.

## Known issues

- ALSA backends are not compiled on this host (no dev headers); verify on the
  Pi or with `libasound2-dev` installed.
- `digital` is mono by declaration; per-voice polyphony needs real per-voice
  state before raising `maxVoices`.
- FM `DECAY` macro scales op decays at note-on; release time is fixed 0.08 s.

## Technical decisions taken

- Single static `zero_core` library; ALSA optional via CMake detection.
- No exceptions/RTTI in the audio path; tests may throw.
- Presets in versioned JSON with a vendored minimal parser; engine id
  validated before applying numeric ids.
- MIDI parser is transport-independent; all transports share `MidiEvent` and
  the bounded `MidiEventQueue` into the audio worker.
- G-funk mono voice shares the existing oscillator/ADSR/SVF primitives; the
  output is tanh-bounded so resonant filter peaks cannot reach the rails.
