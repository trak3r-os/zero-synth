# ZERO-OS handoff — G-funk voices and Audioface integration

Review snapshot: 2026-12-08, 13:09 Europe/Madrid. Work in
`~/Code/zero-synth` and follow
[`AGENTS.md`](../AGENTS.md). Use this brief for the current engine priorities
and the [previous handoff](IMPLEMENTATION_HANDOFF.md) for gadget setup,
Audioface route commands, wiring and board tests.

## Sound direction

**West Coast means G-funk in this brief.** The first sounds to deliver are a
high monophonic lead that slides between notes, a round bass with a firm
attack, and sustained chords or stabs that fit around them. The existing
`westcoast` engine implements a modular-style oscillator, wavefolder and
low-pass gate. Keep its engine ID and existing parameter IDs for presets.
Give it a descriptive display name such as **Complex Oscillator** and add
the G-funk sounds as a separate patch bank. Lead with the glide lead and bass,
then fill out the bank using FM and Digital where their timbre fits.

Musical reference: [XL Middleton's guide to G-funk](https://www.thewire.co.uk/in-writing/the-portal/xl-middleton-guide-tog-funk).

## What exists today

- The registry and offline renderer have four built-in engine IDs:
  `sine`, `westcoast`, `fm` and `digital`. SINE has the earlier mix,
  tuning, sustain and glide fixes. FM already has four operators and three
  topologies. Digital already has formant and wavetable models. Reuse these
  implementations. [Registry](../src/core/engine_registry.cpp),
  [FM](../src/engines/fm_engine.cpp), [Digital](../src/engines/digital_engine.cpp).
- Host Release builds complete with warnings, both without ALSA and against
  the real Ubuntu libasound with extracted development headers. A probe of
  the actual backend negotiated two channels at 44,100 Hz on ALSA `null`.
  A local ALSA sequencer loopback delivered pitch bend `-8192, 0, +8191`
  unchanged. These were host probes.
- The new `zero-os-daemon` executable compiles. Its offline smoke command
  reported success while producing a silent 88,200-frame WAV: the note is
  started before `renderToFile()` initializes and clears the engine.
  The service still runs `zero-render-demo`. The current gadget script
  links only `f_midi`, and the installer installs the two older tools.
  [Daemon](../src/app/daemon_main.cpp#L94),
  [Service](../systemd/zero-os.service#L12),
  [Installer](../scripts/install.sh#L23),
  [Gadget](../scripts/setup-usb-gadget.sh#L41).
- The preset renderer exists, while `presets/` and `simulator/` still
  contain only placeholders. No OLED or control driver is wired in.
  The previous `DEVELOPMENT_STATUS.md` misses the new engines and daemon
  and gives conflicting information about ALSA. Reconcile it with current
  commands and outcomes in the next implementation pass.

## 1. Restore the baseline

1. Re-run the suite before editing. The 13:09 snapshot passed **57/58 unit
   cases and 13/15 CTest entries**. The remaining failure,
   `WestCoast.VelocityChangesTimbre`, expects 10% more zero crossings at
   high velocity. A crossing count is sensitive to waveform shape and
   pitch. Render two fresh, identically configured instances over the
   same audible window and compare level-normalized spectra or relative
   energy in selected bands to check the expected harmonic change.
   The partial final test block,
   carrier phase advance and direct CC 21–24 mapping were corrected during
   this review. Keep those changes and test all four CCs on each applicable
   engine. [Engine tests](../tests/test_engines_new.cpp).
2. The latest wavefolder code clears its scratch block. Keep that fix and
   cover it with a block-size and release regression. Digital gained
   normalization in the formant path. In the latest identical two-second
   phrase, samples at the 16-bit output rails were **1,240/176,400** for
   `westcoast`, **54,190/176,400** for FM, **4,780/176,400** for Digital
   and **0** for SINE. Check raw float peaks ahead of both PCM and WAV
   clipping for single notes, overlapping notes, maximum supported chords
   and patch changes. Fix the source gain before voicing the presets.
3. Use a fresh instance or release the original held note before each
   release test. The FM test currently starts note 60, then checks the
   release of note 64 while note 60 is still held. Retain tests for real
   Note Off, CC64 and panic behavior, including tests at full polyphony.
   Check phase and frequency with modulation turned down and the measuring
   window inside the audible envelope.
4. Fix gain staging in FM and Digital. [The smoother](../src/dsp/smoother.h)
   resets the current value while the target remains at its old value.
   Set both when initializing a patch and test that defaults hold steady
   before any edit. Give FM each voice its own feedback history and make
   parameter smoothing independent of block length. Check
   that a held FM chord can sustain when the patch asks for it. In Digital,
   use actual band-pass resonators for vocal formants, bound their summed
   gain and test vowel spectra at low and high notes. The Digital engine
   advertises two voices but has one phase, note, envelope and filter bank.
   Declare mono until it actually renders separate voices. Document whether
   Decay is applied live or on the next trigger. Test the behavior the UI
   exposes.
5. Make the offline daemon smoke path produce audible samples and check
   both the peak and the release. Share preset loading with the renderer
   and validate the preset's engine ID before applying numeric IDs. Test
   loading legacy presets and switching between two engines that reuse
   the same numeric IDs for different parameters.

## 2. Ship the first G-funk bank

Keep the first voice engine small. A monophonic subtractive voice can share
the current oscillator, envelope and filter primitives where they meet
the tests. Add a dedicated engine ID such as `gfunk` if a distinct mono
voice is needed. The current polyphonic SINE glide is per voice and does
not implement held-note priority or legato phrasing across different notes.

| Patch | Sound and implementation | Playability check |
| --- | --- | --- |
| **Glide Whistle** | Mostly sine or triangle, a small amount of brighter waveform, continuous phase through legato, delayed vibrato | Play in the high register. Overlapping notes glide, releasing the newest note returns to the previous held note, and separated notes articulate cleanly. |
| **Cruise Bass** | Fundamental plus low octave, pulse or saw for the attack, short resonant low-pass envelope | The bass has an audible attack on small speakers, with controlled low end. Verify both detached sixteenths and an occasional slide. |
| **Rubber Bass** | Pulse width and filter envelope movement, velocity to cutoff, modest drive | Velocity changes the bite and a cutoff sweep remains free of clicks and level jumps. |
| **Electric Keys** | FM electric piano or clav-style attack with separate carrier and modulator decays, enough sustain for chords | A held three- or four-note voicing stays audible. Make the upper partials respond to playing dynamics. |
| **Vowel Hook** | Digital formants on a pitched excitation, with a continuous vowel macro for a talkbox-style lead | A sustained note moves through recognizable vowels under MIDI CC with controlled output level. |
| **Soft Chord Stab** | Warm detuned chord voice with a short filter attack and useful release | Play repeated minor 7th or 9th voicings without clipping or stuck notes. |

First acceptance is **Glide Whistle + Cruise Bass**, rendered separately
and heard together in a short, original mid-tempo groove. Add the other
patches once their engines pass the baseline. Use one live engine at a
time and record or render parts for the combined demo. Include an original
phrase with explicit note overlaps and gaps, velocity changes, and a macro
sweep. Save the patches as real versioned JSON under `presets/` and provide
reproducible render commands. For the new mono voice, test elapsed glide
time across block sizes, bend at center and endpoints, last-note priority,
retrigger, panic and quick patch changes.

Use the OLED's main edit page for four useful controls per patch family.
Lead defaults can start with Glide, Vibrato, Brightness and Release. Bass
defaults can start with Cutoff, Envelope Amount, Decay and Drive. Keep the
existing CC 21–24 convention where it fits, map through explicit stable
parameter IDs and show the actual labels and values on the OLED. Support
the EC11 push encoder and five-button layouts through the same menu model
and simulator. Sample I²C/GPIO and save presets off the audio thread.

## 3. Make the bank playable from the Tracker

- Audioface (`~/Code/rpi-audio`) is the USB host for both devices. Tracker
  MIDI out → Audioface → ZERO-OS. ZERO-OS stereo playback → UAC2 capture
  on Audioface → Tracker **USB RETURN**. Use TRACK3R-OS AUDIO mode with
  Return enabled, and 44,100 Hz stereo S16_LE on the Pi Zero link.
- Add the composite USB gadget and bind it on boot. Give the daemon a
  configurable PCM and stable gadget MIDI source discovery, then install
  and start the real daemon through systemd. The current daemon uses
  `default` PCM and opens a sequencer sink with no gadget subscription.
  Treat an audio open failure as a recoverable device error for appliance
  mode. Keep WAV rendering as an explicit offline path.
- Move MIDI changes from the polling thread to a bounded queue. The audio
  worker owns the live engine and applies MIDI, UI and preset changes at
  render boundaries. Provide clean stop and join, snapshot metrics safely,
  preserve PCM tails after short writes, and ensure disconnect or overflow
  cannot leave a sustained note playing. Use one block-boundary patch
  handoff and finish resource cleanup outside rendering.
- First test the daemon with an ALSA virtual device and a separate MIDI
  sender using the same routes for Note On/Off, pitch bend and CC21–24 as
  appliance mode. Then verify on the original Pi Zero and Audioface. Run
  a repeatable Tracker phrase and measure pitch, response to automation,
  callback load, clipping, latency and xruns. Test unplug/replug and
  a cold boot. Record exact commands and negotiated parameters in
  [`DEVELOPMENT_STATUS.md`](DEVELOPMENT_STATUS.md).

Build C++17 for the original ARMv6 hard-float Pi Zero with a matching sysroot.
Keep the offline and ALSA-enabled builds green. Measure on the board before
raising voice caps, adding six-operator FM or expanding the Digital models.
Report host, cross-build and hardware results separately.
