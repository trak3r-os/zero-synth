add_executable(zero_tests
  test_main.cpp
  test_midi_parser.cpp
  test_parameters.cpp
  test_randomizer.cpp
  test_voice_manager.cpp
  test_dsp.cpp
  test_va_dsp.cpp
  test_digital.cpp
  test_engine.cpp
  test_engines_new.cpp
  test_panel.cpp
  test_panel_hw.cpp
  test_panel_link.cpp
  test_panel_display.cpp
  test_panel_screens.cpp
  test_panel_browse.cpp
  test_panel_random.cpp
  test_panel_motion.cpp
  test_engine_switcher.cpp
  test_felucca_ports.cpp
  test_felucca_six.cpp
  test_fm6.cpp
  test_fmcore.cpp
  test_physical.cpp
  test_plaits.cpp
  test_drum.cpp
  test_drums.cpp
  test_synth_engines.cpp
  test_classic_voices.cpp
  test_roland.cpp
  test_engine_stress.cpp
  test_micro.cpp
  test_track3r_link.cpp
  test_zero_link_core.cpp
  test_tracker_discovery.cpp
  test_reconnect.cpp
  test_app_config.cpp
  test_audio_telemetry.cpp
  test_viper.cpp
  test_machines.cpp
  test_nature.cpp
  test_dub.cpp
  test_body.cpp
)
target_link_libraries(zero_tests PRIVATE zero_core)
target_include_directories(zero_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/tracker/zero-link)
set(ZERO_TEST_PRESETS_DIR "${CMAKE_SOURCE_DIR}/presets" CACHE PATH
    "Factory preset directory on the machine that runs the tests")
target_compile_definitions(zero_tests PRIVATE ZERO_PRESETS_DIR="${ZERO_TEST_PRESETS_DIR}")
# Fixture copies of /proc/asound/*, a sysfs-like tree and a boot config for the
# discovery / profile-script tests.
target_compile_definitions(zero_tests PRIVATE ZERO_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

# One ctest entry per suite (filter-based), plus one full run.
add_test(NAME zero_tests_all COMMAND zero_tests)
add_test(NAME suite_randomizer COMMAND zero_tests --filter Randomizer)
add_test(NAME suite_audio_telemetry COMMAND zero_tests --filter AudioTelemetry)
add_test(NAME suite_midi COMMAND zero_tests --filter MidiParser)
add_test(NAME suite_midiqueue COMMAND zero_tests --filter MidiQueue)
add_test(NAME suite_parameters COMMAND zero_tests --filter Parameters)
add_test(NAME suite_voices COMMAND zero_tests --filter VoiceManager)
add_test(NAME suite_dsp COMMAND zero_tests --filter Oscillator)
add_test(NAME suite_dsp_env COMMAND zero_tests --filter Envelope)
add_test(NAME suite_dsp_filter COMMAND zero_tests --filter Filter)
add_test(NAME suite_va_dsp COMMAND zero_tests --filter VaDsp)
add_test(NAME suite_timbre COMMAND zero_tests --filter Timbre)
add_test(NAME suite_fx_rack COMMAND zero_tests --filter FxRack)
add_test(NAME suite_engine COMMAND zero_tests --filter SineEngine)
add_test(NAME suite_registry COMMAND zero_tests --filter Registry)
add_test(NAME suite_offline COMMAND zero_tests --filter OfflineBackend)
add_test(NAME suite_presets COMMAND zero_tests --filter Preset)
add_test(NAME suite_westcoast COMMAND zero_tests --filter WestCoast)
add_test(NAME suite_fm COMMAND zero_tests --filter Fm)
add_test(NAME suite_digital COMMAND zero_tests --filter Digital)
add_test(NAME suite_gfunk COMMAND zero_tests --filter Gfunk)
add_test(NAME suite_felucca COMMAND zero_tests --filter Felucca)
add_test(NAME suite_felucca_six COMMAND zero_tests --filter FeluccaSix)
add_test(NAME suite_fm6 COMMAND zero_tests --filter Fm6)
add_test(NAME suite_fmcore COMMAND zero_tests --filter FmCore)
add_test(NAME suite_physical COMMAND zero_tests --filter Physical)
add_test(NAME suite_plaits COMMAND zero_tests --filter Plaits)
add_test(NAME suite_drum COMMAND zero_tests --filter Drum)
add_test(NAME suite_beatbox COMMAND zero_tests --filter Beatbox)
add_test(NAME suite_soline COMMAND zero_tests --filter Soline)
add_test(NAME suite_synthengines COMMAND zero_tests --filter SynthEngines)
add_test(NAME suite_classic_voices COMMAND zero_tests --filter ClassicVoices)
add_test(NAME suite_viper COMMAND zero_tests --filter Viper)
add_test(NAME suite_critter COMMAND zero_tests --filter Critter)
add_test(NAME suite_elements COMMAND zero_tests --filter Elements)
add_test(NAME suite_dubsiren COMMAND zero_tests --filter Dubsiren)
add_test(NAME suite_gizmo COMMAND zero_tests --filter Gizmo)
add_test(NAME suite_hypersaw COMMAND zero_tests --filter Hypersaw)
add_test(NAME suite_chorus_poly COMMAND zero_tests --filter ChorusPoly)
add_test(NAME suite_jove COMMAND zero_tests --filter Jove)
add_test(NAME suite_acid COMMAND zero_tests --filter Acid)
add_test(NAME suite_japan_trio COMMAND zero_tests --filter JapanTrio)
add_test(NAME suite_mutant COMMAND zero_tests --filter Mutant)
add_test(NAME suite_wavescan COMMAND zero_tests --filter Wavescan)
add_test(NAME suite_wave_tables COMMAND zero_tests --filter WaveTables)
add_test(NAME suite_motor COMMAND zero_tests --filter Motor)
add_test(NAME suite_rotor COMMAND zero_tests --filter Rotor)
add_test(NAME suite_engine_stress COMMAND zero_tests --filter EngineStress)
add_test(NAME suite_newengines COMMAND zero_tests --filter Engines)
add_test(NAME suite_panel COMMAND zero_tests --filter Panel)
add_test(NAME suite_panel_hw COMMAND zero_tests --filter PanelHw)
add_test(NAME suite_panel_link COMMAND zero_tests --filter PanelLink)
add_test(NAME suite_panel_display COMMAND zero_tests --filter PanelDisplay)
add_test(NAME suite_panel_screens COMMAND zero_tests --filter PanelScreens)
add_test(NAME suite_panel_browse COMMAND zero_tests --filter PanelBrowse)
add_test(NAME suite_panel_random COMMAND zero_tests --filter PanelRandom)
add_test(NAME suite_panel_motion COMMAND zero_tests --filter PanelMotion)
add_test(NAME suite_engine_switch COMMAND zero_tests --filter EngineSwitch)
add_test(NAME suite_track3r_link COMMAND zero_tests --filter Track3rLink)
add_test(NAME suite_zero_link_core COMMAND zero_tests --filter ZeroLinkCore)
add_test(NAME suite_tracker_discovery COMMAND zero_tests --filter TrackerDiscovery)
add_test(NAME suite_reconnect COMMAND zero_tests --filter Reconnect)
add_test(NAME suite_app_config COMMAND zero_tests --filter AppConfig)
# Profile script: dry-run diff, apply, idempotency and backups against a temp
# copy of config.txt (no root needed thanks to ZERO_BOOT_DIR/ZERO_CONF_FILE).
add_test(NAME suite_brown COMMAND zero_tests --filter Brown)
add_test(NAME suite_tract COMMAND zero_tests --filter Tract)
add_test(NAME suite_set_profile
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/test_set_profile.sh ${CMAKE_SOURCE_DIR})
add_test(NAME suite_usb_mode
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/test_usb_mode.sh ${CMAKE_SOURCE_DIR})

# The real zero-link.tmod source, built natively against the TRACK3R-OS SDK and driven through its
# ABI entry points with a fake host. Optional: needs a TRACK3R-OS checkout with module/sdk/o3module.h
# (ABI 1.15; developed against feat/OS-APPMIDI-C1 c9c80b11).
#   cmake -DZERO_O3M_SDK_DIR=/path/to/track3r-os ...
set(ZERO_O3M_SDK_DIR "" CACHE PATH "TRACK3R-OS checkout used to build the zero-link app host test")
if(ZERO_O3M_SDK_DIR AND EXISTS "${ZERO_O3M_SDK_DIR}/module/sdk/o3module.h")
  set(ZL_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/zero_link_gen")
  file(MAKE_DIRECTORY "${ZL_GEN_DIR}")
  add_custom_command(
    OUTPUT "${ZL_GEN_DIR}/zero_link_gen.h"
    COMMAND python3 "${ZERO_O3M_SDK_DIR}/tools/o3m_gen.py" gen "${CMAKE_SOURCE_DIR}/tracker/zero-link/module.json"
            --out "${ZL_GEN_DIR}/zero_link_gen.h"
    DEPENDS "${CMAKE_SOURCE_DIR}/tracker/zero-link/module.json"
    COMMENT "o3m_gen.py gen zero_link")
  add_executable(zero_link_app_tests
    test_main.cpp
    test_zero_link_app.cpp
    ${CMAKE_SOURCE_DIR}/tracker/zero-link/zero_link.cpp
    "${ZL_GEN_DIR}/zero_link_gen.h")
  target_link_libraries(zero_link_app_tests PRIVATE zero_core)
  target_include_directories(zero_link_app_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/tracker/zero-link
    "${ZERO_O3M_SDK_DIR}/module/sdk" "${ZL_GEN_DIR}")
  add_test(NAME suite_zero_link_app COMMAND zero_link_app_tests)
endif()
