# AGENTS.md — ZERO-OS permanent project rules

These rules bind every agent and contributor working in this repository.

## Language and communication

- All code, technical documentation, file names, comments and commit messages are in **English**.
- Conversation with the project owner may be in Spanish; the repository stays English-only.

## Target hardware

- Primary target: **Raspberry Pi Zero (original)**, BCM2835, ARM1176JZF-S, ARMv6, 1 GHz single core, 512 MB RAM, 32-bit, **no NEON**, no Wi-Fi.
- Do not confuse it with Raspberry Pi Zero 2 W (ARMv8, quad core).
- Raspberry Pi OS Lite 32-bit, microSD. No desktop, no keyboard, no mouse, no monitor.
- Code and dependencies must be ARMv6 / hard-float ABI compatible (`arm-linux-gnueabihf`, ARMv6 baseline). Never use NEON, ARMv7, ARMv8 or AArch64 instructions.
- Development also happens on Linux x86_64 and macOS; hardware access is abstracted behind interfaces so the DSP core builds and tests anywhere.

## Architecture rules

- **C++17** main language. **CMake** build system. **systemd** for auto-start.
- Audio goes through **ALSA directly**. JACK and PipeWire are not a requirement.
- No Python in the audio path. No Electron. No embedded browser. No desktop environment.
- Keep layers separated: hardware / audio / MIDI transport / DSP engines / parameters / modulation / UI / persistence / TRACK3R protocol / plugin management.
- Engines must not depend on concrete hardware. They depend only on the Engine SDK interfaces.

## Real-time audio rules

Inside the audio thread, never:

- `malloc` / `free` / `new` / `delete`
- file I/O, logging, network I/O
- blocking mutexes
- GPIO, I2C, display updates
- plugin loading

Use preallocated buffers and lock-free queues. Errors are counted and reported, never hidden.

## Honesty rules

- Never present a stub as a complete feature.
- Never invent APIs, test results, benchmarks or hardware compatibility claims.
- Never claim "tested" or "working" without a corresponding executed command in the same session.
- Distinguish simulator tests from real-hardware tests in `docs/DEVELOPMENT_STATUS.md`.
- If hardware is unavailable, implement and test everything independent of it, and write precise instructions for the pending physical test.

## Safety rules

- No commits, pushes, releases or remote modifications without explicit authorization.
- No flashing or modifying the Polyend Tracker firmware automatically.
- No downloading binaries from unknown sources. No proprietary code.
- Respect all third-party licenses; keep `THIRD_PARTY.md` current.
- Scripts that modify system configuration must be idempotent, back up files before changing them, and never run destructive steps without explicit authorization.

## Workflow

Incremental work. Before implementing a feature:

1. Inspect existing code.
2. Identify constraints.
3. Design the minimal viable solution.
4. Implement.
5. Compile.
6. Run tests.
7. Fix errors.
8. Update documentation.
9. Update `docs/DEVELOPMENT_STATUS.md`.

The project must remain buildable after every phase.
