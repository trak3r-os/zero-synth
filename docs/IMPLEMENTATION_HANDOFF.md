# ZERO-OS implementation handoff for Mistral

Review date: 2026-12-08. Work in `~/Code/zero-synth` and follow
[`AGENTS.md`](../AGENTS.md). Use C++17 and keep each implementation slice
buildable. The target is the **original single-core Raspberry Pi Zero**
(ARM1176JZF-S, ARMv6, hard float, no NEON) running 32-bit Raspberry Pi OS Lite.

## USB topology

The **RPi 5 Audioface** (`~/Code/rpi-audio`) is the USB host for both devices.
Connect the Pi Zero's micro-USB OTG data port and the Tracker's USB port to
Audioface host ports. The Pi Zero runs a composite USB peripheral. The Tracker
runs TRACK3R-OS in AUDIO mode with USB RETURN enabled.

| Signal | Path |
| --- | --- |
| Sequencer MIDI | Tracker MIDI out → Audioface MIDI route → ZERO-OS USB MIDI in → synth |
| Stereo synth audio | ZERO-OS local ALSA playback → UAC2 USB IN → Audioface capture → Tracker playback pair 1 → Return L/R |

Use Audioface's existing routes. On the bench, select its Hub mode if the
local pHAT clock is configured, then look up the two device identities and
the actual MIDI port numbers in `rpi-audiod status` and `aconnect -l`. Examples
below use shell variables for identities and ALSA port indexes discovered on
the unit. Audioface routes use one-based stereo pairs and zero-based MIDI
ports.

```sh
sudo rpi-audiod midiroute "$tracker_id/$tracker_midi_port" "$zero_id/$zero_midi_port"
sudo rpi-audiod route "$zero_id" "$tracker_id" --src 1 --dst 1
```

Use 44,100 Hz stereo S16_LE on the Pi Zero. The Tracker's USB endpoints also
negotiate 44,100 Hz. In the pHAT-backed Hub setup, Audioface handles resampling
and clock drift between the USB devices and its local graph. Start with one
MIDI direction and one stereo audio direction. Keep Tracker stems and optional
MIDI replies out of the acceptance scene until the basic path is verified.
USB RETURN is audible at the Tracker's line and headphone outputs. Use a
direct monitor or the Tracker's explicit USB RETURN sample source when
checking the signal.

References: [Audioface route commands](../../rpi-audio/docs/MIDI.md),
[USB device bridges](../../rpi-audio/docs/OUTPUTS.md),
[Tracker profile](../../rpi-audio/config/devices.d/tracker-track3r-os.toml),
[Tracker return settings](../../track3r-os/docs/formats/o3-settings.md).

## Review results

- Fresh Linux x86_64 Release build without ALSA succeeded with warnings.
  CTest passed all 11 entries, and the full runner passed 36/36 cases.
  The offline demo rendered 96,000 frames at 48 kHz, stereo S16, over 2 s.
  The WAV peak was 16,661/32,767 (−5.87 dBFS), with zero full-scale samples.
- Enabling ALSA with Ubuntu's extracted `libasound2-dev` headers exposed a
  missing `<string>` include and stopped the build in
  [`midi_backend.h`](../src/midi/midi_backend.h) /
  [`alsa_midi_backend.h`](../src/midi/alsa_midi_backend.h). A temporary build
  with `-DCMAKE_CXX_FLAGS='-include string'` compiled both backends and passed
  11/11 CTest entries. The workaround was used only for the review probes.
  The optional warnings-as-errors build also fails on omitted
  `ParameterDescriptor::options` initializers. Treat external ALSA headers
  as system includes when building against a staged sysroot.
- The Audioface USB discovery, audio routing and MIDI routing tests passed
  54/54 on the host. The Pi Zero, composite USB gadget, OLED, controls and full
  Tracker signal path still require physical validation. ARMv6 cross-build
  and dependency validation remain open.

### Fix before building new engines

| Priority | Finding | Fix and regression test |
| --- | --- | --- |
| P0 | [SINE mixing](../src/engines/sine_engine.cpp#L147) overwrites the scratch buffer for each voice. A two-note render matched the last note alone sample for sample, while the voice count was two. | Accumulate each enveloped voice with intentional gain staging. Compare a chord to the sum of two independent renders and check worst-case polyphony for clipping. |
| P0 | [Sustain](../src/engines/sine_engine.cpp#L98) starts envelope release immediately on Note Off. With the pedal held, the probe went from one voice to zero in 1,024 samples. [Voice allocation](../src/core/voice_manager.cpp#L15) also treats pedal-held slots as free. | Track key-down, pedal-held and releasing voices consistently. Release the envelope on pedal-up and reuse a held voice only through the defined steal policy. Test spare slots, full polyphony, retrigger, pedal-up and panic. Reset pedal state when resetting the engine. |
| P0 | [Default tuning](../src/engines/sine_engine.cpp#L76) applies −12 semitones at the descriptor's default. The probe measured about 219 Hz for MIDI note 69 using a one-second crossing count. Glide advances a sample-sized step once per block. | Make the factory patch center at 440 Hz, reconcile the detune label/range with its mapping and preserve stable IDs. Document any necessary migration for existing normalized presets. Make glide time independent of block size and test pitch, live detune and glide at 44.1 kHz. |
| P0 | [ALSA PCM](../src/audio/alsa_backend.cpp#L40) omits channel negotiation, ignores setup failures and initializes DSP before negotiation. The instrumented ALSA `null` PCM opened at 44.1 kHz **mono** while the renderer packed stereo. Short writes count as full writes. | Require interleaved stereo S16_LE at the configured rate for the gadget. Check negotiation and initialize DSP with the accepted rate and period. Separate period from ring-buffer size, keep pending frames across short writes, and count actual writes and recoveries. |
| P0 | [ALSA MIDI](../src/midi/alsa_midi_backend.cpp#L36) encodes signed pitch bend as if it were unsigned. A real ALSA sequencer loopback sent `-8192, 0, +8191` and the backend returned `0, -8192, -1`. The current SysEx path adds framing to already framed data and resets parser state on each poll. | Map typed ALSA events directly or explicitly bias bend by 8192 before byte encoding. Use a nonblocking, bounded receive path outside the audio thread. Preserve framing across chunks for any supported SysEx path and discard/count incomplete or oversized messages. Test pitched notes from a separate client and deferred Program Change. |
| P1 | [Oscillator BLEP](../src/dsp/oscillator.cpp#L45) adds the same wrap correction to triangle, saw and pulse. The pulse-width transition has no correction. | Fix the saw sign and correct both pulse edges before shipping Virtual Analog. Use an appropriate band-limited triangle or defer that waveform. Check waveform level, DC and spectral aliasing at high notes. |
| P1 | [SDK](ENGINE_SDK.md) promises sample offsets that SINE ignores. SINE's eight macro descriptors have no DSP mappings. | Implement event offsets in the host or document block-quantized timing until supported. Expose active macros with real targets, and preserve the ability to load existing presets that contain reserved macro IDs. |

## 1. Make the gadget and daemon run

1. Make ALSA a required dependency for appliance builds. Keep explicit
   ALSA-free simulator builds. Add a CMake ARMv6 toolchain using the target
   Raspberry Pi OS sysroot and `-march=armv6zk -mfpu=vfp -mfloat-abi=hard`.
   Inspect `readelf -h -A` for the executable and shipped libraries and
   check the linked runtime and sysroot provenance. Generic armhf package
   names alone give no assurance about the ARMv6 baseline.
2. Replace the MIDI-only [gadget placeholder](../scripts/setup-usb-gadget.sh)
   with one `f_midi` cable and UAC2 synth output. For the initial
   capture-only profile as seen from Audioface, start with the gadget's
   playback attributes `p_chmask=0x3`, `p_srate=44100`, `p_ssize=2` and
   `c_chmask=0`. Verify these on the target kernel and check the resulting
   local playback PCM and host capture PCM. Use a stable product/serial,
   configure `dwc2` in peripheral mode, check ConfigFS/module/UDC readiness,
   and bind after adding both functions. Follow Audioface's gadget lifecycle
   for startup and teardown. Re-running an unchanged setup should exit
   cleanly without a rebind. Keep kernel-specific defaults explicit in docs.
  The current script creates only `midi.usb0` and has no startup unit to
  bind a gadget after reboot.
   [Linux gadget function reference](https://docs.kernel.org/usb/gadget-testing.html#uac2-function).
3. Add a real daemon entry point. Explicitly connect the gadget's local
   RawMIDI input or ALSA sequencer source to the daemon, using stable card
   discovery instead of fixed ALSA numbers. Allow a configured receive
   channel. Put MIDI reception, preset loading and UI commands on the
   control side. Use bounded queues into the render thread, with a defined
   overflow policy that prevents stuck notes. The render thread owns the
   live engine and publishes bounded status snapshots. Panic and device
   disconnect must clear notes and sustain.
4. Give one thread ownership of ALSA streaming. Replace `volatile running_`
   and unsynchronized stats with safe control and snapshot exchange suitable
   for 32-bit ARM. Use interruptible waiting and bounded recovery on
   underrun, suspend and disconnect. Stop and join before closing PCM
   handles. Try a conservative starting period such as 256 frames and
   record the negotiated values and measured CPU headroom. Keep scheduling
   elevation local to the audio worker.
5. Install the daemon in place of the WAV demo in
   [`zero-os.service`](../systemd/zero-os.service). Order it after the
   gadget service and give it a real service user, state directory and
   required device access. Review the current `After=multi-user.target`
   against `WantedBy=multi-user.target` and use only actual dependencies.
   Validate start, stop and unplug with no host streaming. Update
   `README.md`, `docs/INSTALLATION.md`, `docs/USB_GADGET.md`,
   `docs/USB_HOST.md`, `docs/TRACK3R_INTEGRATION.md`, `docs/ROADMAP.md`
   and `docs/DEVELOPMENT_STATUS.md` together to describe Audioface as host.

Implementation reference: [Audioface ConfigFS gadget](../../rpi-audio/gadget/rpi-audio-gadget).

## 2. Add the OLED and both control layouts

- Build a hardware-independent menu and framebuffer first. The same model
  should run in a keyboard-driven simulator and on the Pi. The home screen
  shows the selected engine, preset, MIDI activity and a usable audio-link
  status. Menus cover Engine, Preset and Parameters. Populate the editable
  rows from each engine's descriptors with stable IDs, units, and correct
  stepping for continuous, stepped, enum and toggle values.
- Expose a common set of actions for movement, select and back. Press
  Select to enter a menu or edit a parameter. During editing, movement
  adjusts the value, Select confirms, and Back restores the value at entry.
  Save presets explicitly outside the render thread. A switch of engine or
  preset must publish the new descriptors and values together, so queued
  edits from the previous engine cannot hit reused IDs.
- Start with a 128×64 I²C display at configurable address `0x3c` on GPIO2/3.
  Use the driver for the physical panel. The existing ZERO-OS proposal is
  SSD1306. Audioface uses SH1106, whose page addressing and column offset
  need their own adapter if that module is chosen. Keep I²C on a separate
  worker with the latest framebuffer, bounded retries and dirty-page
  updates. An absent display or slow transfer must leave MIDI and audio
  responsive.

| Configurable layout | Initial binding | GPIO proposal (BCM / physical pin) |
| --- | --- | --- |
| EC11 with push | Rotate moves or edits, short press selects, long press goes back | A 17/11, B 27/13, push 22/15 |
| Five active-low buttons | Up/Down move or edit, Left goes back, Right/OK select | Up 17/11, Down 27/13, Left 6/31, Right 5/29, OK 22/15 |

Use pull-ups to 3.3 V and switch to ground. Select the input layout at boot.
Use monotonic edge timestamps, switch debounce and a quadrature state table.
Emit one logical detent per click and make encoder direction configurable.
An encoder long press must produce only Back, with no Select on release.
Test both layouts against the same navigation and edit cases, including
bounce, detent reversal, cancel and missing hardware.

References: [ZERO-OS pinout](PINOUT.md),
[Audioface OLED and controls](../../rpi-audio/docs/DISPLAY.md).

## 3. Extend the static engine library

1. Keep corrected SINE as the reference. Exercise every built-in engine
   through `EngineRegistry`, the offline renderer and the real daemon.
   Initially run one active engine. Prepare replacements and load presets
   on the control side. Hand off at a block boundary using a short output
   ramp and retire the old instance off the render thread.
2. Implement Virtual Analog first. Start with a single oscillator per
   voice, saw and pulse, amplitude ADSR and low-pass SVF. Begin with a
   conservative voice cap and measure on the original Zero before raising
   it. Make cutoff, resonance, level and pulse width editable with bounded
   smoothing, and test pitch, waveform behavior and chord gain.
3. Add a minimal two-operator FM engine next with ratio, modulation index,
   output envelope and level. Exercise high notes and modulation settings
   for finite output and aliasing. Defer four operators, wavetable, drums
   and dynamic plugins until the measured CPU budget supports them.
4. Give each engine a stable string ID and each parameter a stable numeric
   ID within that engine. Keep the v1 JSON preset format usable and record
   any range or default migrations. Test Note On/Off, reset, bend, velocity,
   voice limits, patch round-trip and finite stereo output across supported
   block sizes. Keep lookup tables, envelopes and buffers preallocated.

## Acceptance evidence to record

- **Host:** clean CMake and CTest with ALSA disabled and with ALSA required,
  plus an ALSA `null`/sequencer smoke test and a hardware-free UI simulator
  run. Use the actual daemon entry point for the ALSA smoke test.
- **ARMv6:** record the compiler, target sysroot, ELF attributes and loaded
  runtime dependencies. On the original Zero report underruns, drops,
  clipping, CPU per period and maximum block time at worst-case voice
  count during rapid control input.
- **Bench:** on Audioface capture `lsusb -t`, `arecord -l`, `aplay -l`,
  `aconnect -l` and `rpi-audiod status`. Confirm that ZERO-OS is a stereo
  capture source and that the Tracker exposes a stereo playback pair.
  Start with a Tracker duplex profile with the smallest practical number
  of stem channels. If either bridge waits for isochronous bandwidth, check
  Audioface's USB port topology and try separate root ports for full-speed
  devices. Play a known Tracker MIDI phrase including note-off,
  a chord and pitch bend. Confirm the MIDI reaches the Zero, measure the
  Zero's stereo signal on Audioface and verify Tracker USB RETURN at the
  headphones. Measure MIDI-to-audio latency and log xruns during a
  sustained run. Repeat after replugging and after a cold boot with no
  external host on Audioface's USB-C. Check each available OLED and control
  assembly during playback, and record any hardware that remains pending.
