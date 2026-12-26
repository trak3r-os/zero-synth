cmake_minimum_required(VERSION 3.16)
project(zero-os VERSION 0.1.0 LANGUAGES C CXX)

# ZERO-OS — embedded multi-engine synthesizer for Raspberry Pi Zero (ARMv6).
# Multiplatform: builds on Linux x86_64, macOS and Raspberry Pi OS Lite 32-bit.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(ZERO_ENABLE_ALSA   "Build the ALSA audio/MIDI backends when libasound is available" ON)
option(ZERO_ENABLE_TESTS  "Build the test suite" ON)
option(ZERO_ENABLE_TOOLS  "Build command line tools" ON)
option(ZERO_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)

add_compile_options(-Wall -Wextra -Wpedantic)
if(ZERO_WARNINGS_AS_ERRORS)
  add_compile_options(-Werror)
endif()

# --- Optional ALSA detection (absent on build hosts without libasound2-dev) ---
set(ZERO_HAS_ALSA OFF)
if(ZERO_ENABLE_ALSA)
  find_path(ALSA_INCLUDE_DIR alsa/asoundlib.h)
  find_library(ALSA_LIBRARY NAMES asound)
  if(ALSA_INCLUDE_DIR AND ALSA_LIBRARY)
    set(ZERO_HAS_ALSA ON)
    message(STATUS "ZERO-OS: ALSA found (${ALSA_LIBRARY}) — ALSA backends enabled")
  else()
    message(STATUS "ZERO-OS: ALSA not found — building with dummy audio/MIDI backends only")
  endif()
endif()

# Vendored Felucca-Engines (MIT) fixed-point cores, built as C99 through a
# narrow bridge. One translation unit: it includes the upstream sources.
add_library(felucca_bridge STATIC src/engines/felucca/felucca_bridge.c)
set_target_properties(felucca_bridge PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
target_include_directories(felucca_bridge PUBLIC src)
# Upstream C99 relies on GCC/Clang wrap semantics; keep warnings non-fatal here.
target_compile_options(felucca_bridge PRIVATE -Wno-unused-function -Wno-unused-parameter)

# Vendored FM6 core (Apache-2.0, third_party/fm6-core) built as C99 through our
# original bridge. One translation unit: it includes the upstream source.
add_library(fm6_bridge STATIC src/engines/fm6/fm6_bridge.c)
set_target_properties(fm6_bridge PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
target_include_directories(fm6_bridge PUBLIC src)
target_compile_options(fm6_bridge PRIVATE -Wno-unused-function -Wno-unused-parameter)

# Vendored Plaits DSP subset (MIT, third_party/plaits): the three model
# engines we drive (string, modal, particle) plus their physical-modelling /
# noise / fx dependencies and the two extracted LUTs.
add_library(plaits_dsp STATIC
  third_party/plaits/plaits/dsp/engine/string_engine.cc
  third_party/plaits/plaits/dsp/engine/modal_engine.cc
  third_party/plaits/plaits/dsp/engine/particle_engine.cc
  third_party/plaits/plaits/dsp/physical_modelling/string.cc
  third_party/plaits/plaits/dsp/physical_modelling/string_voice.cc
  third_party/plaits/plaits/dsp/physical_modelling/modal_voice.cc
  third_party/plaits/plaits/dsp/physical_modelling/resonator.cc
  third_party/plaits/plaits_luts.cc
  third_party/plaits/stmlib/dsp/units.cc
  third_party/plaits/stmlib/utils/random.cc
)
target_include_directories(plaits_dsp PUBLIC third_party/plaits)
# TEST selects stmlib's portable host implementations (no ARM asm) — the
# upstream-supported path for non-Cortex-M builds.
target_compile_definitions(plaits_dsp PRIVATE TEST)
target_compile_options(plaits_dsp PRIVATE -Wno-unused-parameter -Wno-sign-compare)

add_library(zero_core STATIC
  src/core/parameter.cpp
  src/core/engine_registry.cpp
  src/core/patch_randomizer.cpp
  src/core/engine_switcher.cpp
  src/core/voice_manager.cpp
  src/core/app_config.cpp
  src/usb/tracker_discovery.cpp
  src/midi/midi_parser.cpp
  src/audio/wav_writer.cpp
  src/audio/offline_backend.cpp
  src/presets/preset.cpp
  src/presets/json.cpp
  src/link/track3r_link.cpp
  src/dsp/oscillator.cpp
  src/dsp/envelope.cpp
  src/dsp/filter.cpp
  src/dsp/table_synth.cpp
  src/engines/va_engine_base.cpp
  src/engines/fx_rack_engine.cpp
  src/engines/viper_engine.cpp
  src/engines/hypersaw_engine.cpp
  src/engines/motor_engine.cpp
  src/engines/rotor_engine.cpp
  src/engines/brown_engine.cpp
  src/engines/tract_engine.cpp
  src/engines/sine_engine.cpp
  src/engines/westcoast_engine.cpp
  src/engines/fm_engine.cpp
  src/engines/digital_engine.cpp
  src/engines/gfunk_engine.cpp
  src/engines/chorus_poly_engine.cpp
  src/engines/ladder_mono_engine.cpp
  src/engines/layered_pcm_engine.cpp
  src/engines/oracle_engine.cpp
  src/engines/padsynth_engine.cpp
  src/engines/felucca/felucca_port_engine.cpp
  src/engines/fm6_engine.cpp
  src/engines/physical_engine.cpp
  src/engines/plaits_engine.cpp
  src/engines/drum_engine.cpp
  src/engines/beatbox_engine.cpp
  src/engines/soline_engine.cpp
  src/engines/jove_engine.cpp
  src/engines/acid_engine.cpp
  src/engines/mutant_models.cpp
  src/engines/mutant_engine.cpp
  src/engines/wavescan_tables.cpp
  src/engines/wavescan_engine.cpp
  src/engines/critter_engine.cpp
  src/engines/elements_engine.cpp
  src/engines/dubsiren_engine.cpp
  src/engines/gizmo_engine.cpp
  src/ui/panel_model.cpp
  src/ui/panel_view.cpp
  src/ui/engine_emblems.cpp
  src/ui/fm_graph.cpp
  src/ui/gfx.cpp
  src/ui/gfx_font.cpp
  src/ui/panel_scenes.cpp
  src/ui/param_graphs.cpp
  src/ui/param_pages.cpp
  src/ui/preset_list.cpp
  src/ui/sound_roller.cpp
  src/ui/scope_view.cpp
  src/ui/engine_catalog.cpp
  src/ui/user_presets.cpp
  src/ui/panel_settings.cpp
  src/ui/panel_input.cpp
  src/ui/gpio_panel_input.cpp
  src/ui/ssd1306.cpp
  src/ui/panel_worker.cpp
  src/app/daemon_main.cpp
)
target_include_directories(zero_core PUBLIC src)
target_compile_definitions(zero_core PUBLIC ZERO_OS_VERSION="${PROJECT_VERSION}")
target_link_libraries(zero_core PUBLIC felucca_bridge fm6_bridge plaits_dsp)
if(ZERO_HAS_ALSA)
  target_sources(zero_core PRIVATE
    src/audio/alsa_backend.cpp
    src/midi/alsa_midi_backend.cpp
  )
  target_compile_definitions(zero_core PUBLIC ZERO_HAS_ALSA=1)
  # SYSTEM: silence -Wpedantic noise from ALSA's own headers.
  target_include_directories(zero_core SYSTEM PUBLIC ${ALSA_INCLUDE_DIR})
  target_link_libraries(zero_core PUBLIC ${ALSA_LIBRARY})
endif()

if(ZERO_ENABLE_TOOLS)
  add_subdirectory(tools)
endif()

if(ZERO_ENABLE_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
