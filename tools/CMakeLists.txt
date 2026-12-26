add_executable(zero-render-demo render_demo.cpp)
target_link_libraries(zero-render-demo PRIVATE zero_core)

add_executable(zero-usb-diag usb_diag.cpp)
target_link_libraries(zero-usb-diag PRIVATE zero_core)

add_executable(zero-os-daemon ${CMAKE_SOURCE_DIR}/src/app/daemon_main.cpp)
target_link_libraries(zero-os-daemon PRIVATE zero_core)

add_executable(zero-render-preset render_preset.cpp)
target_link_libraries(zero-render-preset PRIVATE zero_core)

add_executable(zero-engine-check engine_check.cpp)
target_link_libraries(zero-engine-check PRIVATE zero_core)

add_executable(zero-panel-sim panel_sim.cpp)
target_link_libraries(zero-panel-sim PRIVATE zero_core)

add_executable(zero-oled-shot oled_shot.cpp)
target_link_libraries(zero-oled-shot PRIVATE zero_core)

add_executable(zero-ui-bench ui_bench.cpp)
target_link_libraries(zero-ui-bench PRIVATE zero_core)

add_executable(zero-mix-wav mix_wavs.cpp)

# Drives a running daemon over ALSA sequencer SysEx with the Tracker app's own protocol core
# (tracker/zero-link/zl_core.h): stands in for a Tracker when none is attached. ALSA only.
if(ZERO_HAS_ALSA)
  add_executable(zero-link-probe link_probe.cpp)
  target_link_libraries(zero-link-probe PRIVATE zero_core)
  target_include_directories(zero-link-probe PRIVATE ${CMAKE_SOURCE_DIR}/tracker/zero-link)

  # MIDI -> sound latency / capture xruns at the ALSA Loopback end of a running daemon
  # (scripts/latency-bench.sh drives it). ALSA only.
  add_executable(zero-latency-probe latency_probe.cpp)
  target_link_libraries(zero-latency-probe PRIVATE zero_core)
endif()

add_executable(zero-engine-bench engine_bench.cpp)
target_link_libraries(zero-engine-bench PRIVATE zero_core)

add_executable(zero-random-patch random_patch.cpp)
target_link_libraries(zero-random-patch PRIVATE zero_core)

add_executable(zero-engine-catalog engine_catalog.cpp)
target_link_libraries(zero-engine-catalog PRIVATE zero_core)
