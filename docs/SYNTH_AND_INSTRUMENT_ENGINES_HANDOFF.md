# ZERO-OS handoff — synth engines and factory sounds

Work in `~/Code/zero-synth` under [AGENTS.md](../AGENTS.md). Start with
warm stereo chord pads, singing mono leads and basses, and layered
digital patches with recognizable attacks and long evolving sustains.
The first delivery is a playable factory bank for each of the four
synths below. This program can run alongside the
[FM-1 expansion](FM1_ENGINE_EXPANSION_HANDOFF.md). Every engine is a
MIDI-playable sound source sequenced from the Tracker.

Target the original single-core ARMv6 Raspberry Pi Zero with hard float,
32-bit Raspberry Pi OS Lite and ALSA at 44.1 kHz. Keep engine registration,
state, preset validation and song recall compatible with the Engine SDK.
Publish descriptors so the panel and ZERO LINK can discover the same
controls. Build with original DSP, existing primitives and audited sources.
Create original patch names, sound assets and demo phrases. Use the
hardware manuals below as synthesis references.
[Engine SDK](ENGINE_SDK.md),
[Tracker Song Link](TRACK3R_TMOD_HANDOFF.md),
[ZERO LINK live editor](TRACK3R_LIVE_EDITOR_HANDOFF.md).

## 1. Chorus Poly — Juno-style pads and keys

Proposed engine ID `chorus_poly`. Start with a phase-stable oscillator
that produces saw and pulse, PWM, a phase-related octave-down sub, and
per-voice envelopes and resonant low-pass filtering. Put a gentle
high-pass and a pair of cheap modulated delay taps on the stereo voice
sum. Smooth chorus blend and provide a centered dry mode. Reuse the
band-limited oscillator, envelope and voice allocator. The first
polyphony target is six voices including releases, pending board
measurements. The current `analog` PWM Brass patch is the dry listening
reference. [JUNO-60 voice architecture](https://cdn.roland.com/assets/media/pdf/JUNO-60_OM.pdf#page=34),
[Roland on the stereo chorus](https://www.roland.com/global/products/rc_juno-60_chorus/),
[current Analog preset](../presets/analog/pwm_brass.json).

- **Factory bank** — Midnight Ensemble (slow PWM strings), Amber
  Comp (warm G-funk chord stabs), Soft Focus (dark sub-light pad with a
  long release) and Polar Keys (bright, short chorus keys).
- **CC 21–24** — Cutoff, PWM Depth, Chorus Mix and Release.
- **Audition** — play an overlapping seventh-chord progression with
  chorus off and on. Listen for defined attacks, a warm stereo spread
  and retained bass in the mono fold-down. Verify sustain and voice
  stealing with long releases, a smooth chorus bypass and delay tails
  that clear on panic.

## 2. Ladder Mono — Moog-style basses and leads

Proposed engine ID `ladder_mono`. Start with two band-limited oscillators
and add a third for detuned lead and stacked octave patches. Use a
driven mixer into a bounded nonlinear four-pole resonant low-pass
ladder, with filter and amp contours and keyboard tracking. Reuse
existing note-priority, glide and retrigger behavior where it fits.
Compare its cutoff and drive response directly with the SVF-based
`gfunk` and the existing `analog` engine. Keep their IDs and patches.
Use bounded coefficient updates and drive shaping. Add oversampling only
where aliasing measurements and the ARMv6 audio budget justify it.
[Minimoog Model D oscillator bank](https://api.moogmusic.com/sites/default/files/2022-11/Minimoog_Model_D_Manual.pdf#page=16),
[ladder and filter contour](https://api.moogmusic.com/sites/default/files/2022-11/Minimoog_Model_D_Manual.pdf#page=29),
[current G-funk voice](../src/engines/gfunk_engine.cpp).

- **Factory bank** — Rubber Pocket (rounded resonant bass), Chrome
  Line (gliding high lead), Low Beam (solid octave bass) and Hot
  Contour (driven bite with a strong filter envelope).
- **CC 21–24** — Cutoff, Resonance, Drive and Glide. Use CC 1 for
  vibrato and preserve the bend range of the patch.
- **Audition** — play a syncopated bass phrase, then an overlapping
  lead phrase with bend and glide. Compare spaced notes with legato and
  check the note-priority fallback. Sweep cutoff, drive and resonance
  at both ends of the keyboard. Check tuning, finite output, gain before
  output limiting and aliasing at high pitches and high drive.

## 3. Layered PCM — JV-style pads, choirs and keys

Proposed engine ID `layered_pcm`. Start with two independently enveloped
tones per note. A tone can read an original one-shot or looped multisample
and has its own pitch, filter, gain, pan, key range and velocity range.
Add soft fades across velocity layers. Share the pitched sample reader
with the FM-1 sampler work if ready. Otherwise implement a minimal
bounded one-shot and loop reader and share it when the sampler lands.
Generate or record a compact original bank of strings, airy vowel
textures, bell attacks, mallets and synth waves. Prepare immutable
sample data off-thread with explicit decoded memory and active tone
limits. Start with one active patch. Add up to four tones per patch once
the two-tone bank meets the board budget. Use the D-50 attack and
synth-sustain idea as a patch configuration here if it shares the tone
path. [Roland JV-1080 patch and tone architecture](https://static.roland.com/assets/media/pdf/JV-1080-Manual-E.pdf#page=6),
[Roland on LA synthesis](https://www.roland.com/global/promos/d-50_30th_anniversary/).

- **Factory bank** — Orbital Choir (airy vowels over a dark bed),
  Metro Strings (layered keyboard ensemble), Prism Keys (mallet
  attack with a blooming sustain) and Soft Relay (velocity-layered
  synth brass). Give each tone a distinct job that can be heard in a
  solo diagnostic render.
- **CC 21–24** — Tone Balance, Brightness, Attack and Release. Apply
  Brightness through the tone filters and keep each tone's envelope
  offset when the patch macros change.
- **Audition** — replay the same phrase across at least two mapped
  pitches and velocities. Verify smooth loop seams and layer transitions,
  release under sustain, and the maximum-cost chord with tails active.
  Bind patches to stable wave selectors that survive reordering of the
  asset list. Validate a missing asset before changing the sounding patch.

## 4. Spectral Pads — evolving stereo textures

Use the proposed ID `padsynth`. Spread harmonics into seeded spectral
bands and prepare band-limited loop tables by inverse FFT during asset
generation or patch preparation. Start with two related spectral
profiles per patch and smoothly blend them during sustained notes.
Use a bounded set of pitch ranges and cap the active table cache. Let
the stereo profiles create width with chorus bypassed. A live morph
uses prepared tables. Rebuilding the spectrum is a patch preparation
operation. Record the seed, generator and its dependencies.
[Nasca's PADsynth method and public-domain example](https://zynaddsubfx.sourceforge.io/doc/PADsynth/PADsynth.htm).

- **Factory bank** — Tape Horizon (worn string ensemble), Glass
  Weather (metallic partials emerge over a soft pad), Tide Choir
  (slow-moving vowel texture) and Afterlight (dark-to-bright swell).
- **CC 21–24** — Morph, Brightness, Stereo Spread and Release.
- **Audition** — hold a chord through the morph, release it and
  repeat it an octave up. Verify seamless loops, repeatable assets
  from a saved seed, tuning by pitch zone and a smooth stereo-to-mono
  fold-down. Include a dry render that makes the spectral movement audible.

Chorus Poly and Ladder Mono can advance while Layered PCM assets are being made.
If the sample path stalls, ship Spectral Pads next and resume Layered PCM
as soon as the bounded reader works. Compare the banks with existing
`analog`, `gfunk`, `fm` and `digital` patches using matched levels.
Keep existing engine and preset IDs stable. [Engine registry](../src/core/engine_registry.cpp).

## 5. Follow-up synth and instrument ideas

Try a polyphonic vector wavetable voice after the four banks. Give it
four original band-limited spectra and an envelope or joystick-style
macro pair that moves through their mix during a held chord. Audition
its motion against the current mono Digital WAVETABLE mode and the
two-profile Spectral Pads blend before choosing a separate engine.
[Current Digital voice](../src/engines/digital_engine.cpp).

Voice a detuned analog brass and a slow oscillator-beating pad using
the current Analog engine or the forthcoming TRIO port. Try key-tracked
filter envelopes and modest tuning offsets before adding a new voice
architecture. Compare dry chords with Chorus Poly to hear the oscillator
beating clearly. [FM-1 TRIO port plan](FM1_ENGINE_EXPANSION_HANDOFF.md).

## 6. Additional instruments

Keep the earlier instrument shortlist available after the synth banks.

| Candidate | Implementation and musical target | Acceptance |
| --- | --- | --- |
| **Winds** (`winds`) | Start with a clarinet-style reed and a short bore delay. Add a flute-style jet and then a lip-reed brass model if they each deliver a distinct response. Expose Breath, Color, Noise and Vibrato. First patches are Round Reed, Air Flute and Soft Brass. | Velocity starts the phrase and CC 2 controls ongoing breath. The listener should be able to swell a held note from quiet to bright. Verify pitch across the supported range, quiet attacks, legato, and a clean return to silence after breath off or Note Off. |
| **Attack + Sustain** (`attack_sustain`, if distinct) | Prototype in Layered PCM with a short original transient and a pitched oscillator sustain. If it needs a separate voice path, reuse the bounded transient reader, oscillator and filter. Try a glass attack over a warm pad, mallet choir and keyed brass. | Both parts should be audible in a diagnostic render, with velocity changing their balance. Check overlapping notes, click-free transient end, transposition and patch recall. |
| **Bowed Strings** (`bowed`) | Port or adapt the pinned STK **Bowed** waveguide. Use two traveling-wave delays and a bounded bow interaction. Provide bow pressure, speed, position and vibrato. Voice a dark cello, a glassy sul ponticello string and a slow bowed bass. | A held bow keeps injecting energy and changes color as pressure rises. Test stopped-bow decay, legato, minimum playable pitch and stable output at the corners of pressure and position. [STK Bowed](https://github.com/thestk/stk/blob/6aacd357d76250bb7da2b1ddf675651828784bbc/src/Bowed.cpp). |
| **Pulsar / FOF** (`pulsar`) | Start with a pitch-synchronous train of short windowed bursts. Make burst width and internal frequency independently controllable. Add a voiced FOF mode using a small number of damped sinusoidal formants. Use original DSP and vowel targets. Voice a nasal bass, an animated vowel lead and a bright digital stab. | The note trigger rate establishes pitch while burst shape moves the spectrum. Verify the pitch stays put during the timbre sweep. Bound the total bursts in flight, choose a high-note antialiasing strategy and check that release drains the burst pool. [Curtis Roads](https://www.curtisroads.net/s/EvolutionGranSynth_9Jun06.pdf), [Csound FOF description](https://csound.com/docs/manual/fof.html). |
| **Stochastic Oscillator** (`stochastic`) | Write a bounded, seeded random-walk oscillator inspired by dynamic stochastic synthesis. Start with a tuned mode where a note controls the cycle period and stochastic breakpoints reshape it. Add a free-pitch mode as a deliberate patch choice. Voice an unstable lead, a slowly moving drone and a metallic texture. | A fixed seed and input phrase should reproduce the same render. Parameter extremes must preserve positive segment durations and bounded levels. Verify that tuned mode follows notes and that a live variation sweep changes the spectrum without clicks. [Xenakis synthesis overview](https://www.iannis-xenakis.org/en/stochastic-synthesis/), [Gendy1 reference](https://doc.sccode.org/Classes/Gendy1.html). |
| **Hammered Strings** (`hammered`) | Start with one velocity-sensitive filtered hammer exciting a lossy, slightly dispersive string waveguide, with a shared lightweight soundboard. Begin with a felt-piano patch and a struck zither. Add coupled unisons or sympathetic strings after basic tuning and damping work. | Note Off should damp the string unless CC 64 is held. Compare soft and hard strikes for both level and spectrum. Check retrigger, the bass through treble range, worst-case sustain and voice stealing. [Digital waveguide reference](https://www.ee.columbia.edu/~dpwe/classes/e6820-2004-01/papers/Smith92-pmudw.pdf), [hammer and string modeling reference](https://doi.org/10.1088/0034-4885/69/1/R01). |
| **SoundFont Instruments** (`soundfont`, optional) | When the WAV/sample engine is stable, consider a bounded SF2 adapter using pinned TinySoundFont. Instrument banks add key zones, velocity layers and program/bank recall. Start with one owned or explicitly licensed small fixture bank. | Set the voice cap and initialize channel state before audio starts. Prove Note On, Program Change, release and rendering stay allocation-free in the configured path. Cap decoded bank memory, reject malformed or oversized files, and verify that a missing bank gives a useful load error. [Pinned TinySoundFont](https://github.com/schellingb/TinySoundFont/tree/a3621a19c6504885cd9583e6e26c35bc954fc8ec). |

Audit STK dependencies per class and retain the exact license. Allocate
delays during initialization and keep the sample rate instance-local.
Route breath through the existing MIDI/control path and test Tracker CC 2
before depending on pressure messages. [Pinned STK clarinet](https://github.com/thestk/stk/blob/6aacd357d76250bb7da2b1ddf675651828784bbc/src/Clarinet.cpp),
[STK license](https://github.com/thestk/stk/blob/6aacd357d76250bb7da2b1ddf675651828784bbc/LICENSE).

Keep the dependencies narrow. A shared physical-model adapter can serve
multiple models where their render contracts agree. Each model needs a
stable ID and a patch that demonstrates its own synthesis behavior.
When a candidate overlaps an engine already delivered in the FM-1
expansion, reuse that engine or its DSP primitives where practical.
Record the exact differences that justify a new instrument.

## Integration and exit criteria

1. Make each instrument available in the existing registry, daemon,
   renderer and panel. Give it four meaningful CC 21–24 macros with
   stable IDs. Document additional MIDI controls, power-on defaults and
   whether a parameter is live, changes the next note or rebuilds a patch.
   Preserve existing preset and song IDs.
2. Keep the live DSP preallocated. Parse patches, generate tables, load
   samples and prepare engine swaps off the render thread. Use instance-local
   voice state, explicit limits for delay length, table and sample memory,
   and bounded release and feedback. Keep a single active instrument
   through the existing daemon while measuring.
3. Ship the four named patches per first-wave engine and reproducible
   comparison WAVs at 44.1 kHz. Render a syncopated bass and legato lead
   for Ladder Mono, a dry and stereo chord phrase for Chorus Poly, and
   a held progression with release tails for the two digital pad engines.
   Include the macro sweeps, measure gain before output limiting, and
   compare matched loudness when auditioning. Run the existing suite plus
   engine-specific pitch, control, release, preset round-trip and
   allocation checks in Release and under sanitizers.
4. Pin reused source and assets and update [THIRD_PARTY.md](../THIRD_PARTY.md).
   Record host, ARMv6 build and measured on-board results separately in
   [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md). The board test uses
   **Tracker MIDI → Pi 5 Audioface → ZERO-OS → Tracker USB Return** and
   measures real voice limits, missed audio deadlines and latency with
   automation. For Layered PCM, report decoded asset memory, simultaneous
   notes and active tones separately. For the pad engines, include long
   overlapping releases and stereo processing in the benchmark. Continue
   with host work while hardware is unavailable.
