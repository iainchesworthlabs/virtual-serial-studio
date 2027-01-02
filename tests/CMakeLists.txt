# SPDX-License-Identifier: GPL-3.0-or-later
#
# Unit and system suites.  Both use the in-tree framework in framework/.
#

set(VSS_UNIT_TEST_SOURCES
  framework/main.cpp
  unit/test_agent_proto.cpp
  unit/test_agent_server.cpp
  unit/test_remote_studio.cpp
  unit/test_bus_line.cpp
  unit/test_bytes.cpp
  unit/test_control_audit.cpp
  unit/test_control_gateway.cpp
  unit/test_control_junit.cpp
  unit/test_control_licence_watch.cpp
  unit/test_control_limiter.cpp
  unit/test_control_lines.cpp
  unit/test_control_loopback.cpp
  unit/test_control_private_file.cpp
  unit/test_control_proto.cpp
  unit/test_control_token.cpp
  unit/test_control_token_file.cpp
  unit/test_debug_redact.cpp
  unit/test_debug_server.cpp
  unit/test_break_marks.cpp
  unit/test_break_order.cpp
  unit/test_debug_trace_text.cpp
  unit/test_document.cpp
  unit/test_driver_package.cpp
  unit/test_driver_setup.cpp
  unit/test_endpoint.cpp
  unit/test_endpoint_reopen.cpp
  unit/test_endpoint_status.cpp
  unit/test_follow_format.cpp
  unit/test_error_and_log.cpp
  unit/test_hub_break.cpp
  unit/test_hub_ninth_bit.cpp
  unit/test_hub_bus.cpp
  unit/test_hub_events.cpp
  unit/test_hub_half_duplex.cpp
  unit/test_hub_latency.cpp
  unit/test_wire_timing.cpp
  unit/test_hub_members.cpp
  unit/test_hub_options.cpp
  unit/test_hub_options_stress.cpp
  unit/test_hub_owner.cpp
  unit/test_hub_read_stage.cpp
  unit/test_hub_prompt_io.cpp
  unit/test_worst_delay.cpp
  unit/test_hub_sources.cpp
  unit/test_hub_sources_stress.cpp
  unit/test_hub_targets.cpp
  unit/test_hub_targets_stress.cpp
  unit/test_hub_timers.cpp
  unit/test_hub_topology.cpp
  unit/test_license.cpp
  unit/test_license_locations.cpp
  unit/test_license_signature.cpp
  unit/test_license_store.cpp
  unit/test_license_words.cpp
  unit/test_licence_reader.cpp
  support/licence_vectors.cpp
  unit/test_listen_transport.cpp
  unit/test_loopback_transport.cpp
  unit/test_machine.cpp
  unit/test_rfc2217.cpp
  unit/test_rfc2217_client.cpp
  unit/test_native_and_com0com.cpp
  unit/test_permissions.cpp
  unit/test_permissions_linux.cpp
  unit/test_permissions_macos.cpp
  unit/test_plugin_access.cpp
  unit/test_plugin_api_adapter.cpp
  unit/test_plugin_api_capture.cpp
  unit/test_plugin_api_decoder.cpp
  unit/test_plugin_api_device.cpp
  unit/test_plugin_api_engine.cpp
  unit/test_plugin_api_fixture.cpp
  unit/test_plugin_api_generator.cpp
  unit/test_plugin_api_instance.cpp
  unit/test_plugin_api_licence.cpp
  unit/test_plugin_api_modifier.cpp
  unit/test_plugin_api_ops.cpp
  unit/test_plugin_api_panel.cpp
  unit/test_plugin_api_trigger.cpp
  unit/test_plugin_bundle_sections.cpp
  unit/test_plugin_decode_store.cpp
  unit/test_plugin_discover.cpp
  unit/test_plugin_generator_feed.cpp
  unit/test_plugin_hash.cpp
  unit/test_plugin_install.cpp
  unit/test_plugin_licence.cpp
  unit/test_plugin_traffic_tap.cpp
  unit/test_plugin_trigger_log.cpp
  unit/test_plugin_lifecycle.cpp
  unit/test_plugin_locations.cpp
  unit/test_plugin_manifest.cpp
  unit/test_plugin_panel_view.cpp
  unit/test_plugin_parameters.cpp
  unit/test_plugin_measure.cpp
  unit/test_plugin_protocol.cpp
  unit/test_plugin_session.cpp
  unit/test_plugin_signature.cpp
  unit/test_plugin_trust_store.cpp
  unit/test_plugin_verify.cpp
  unit/test_profiling.cpp
  unit/test_serial_settings.cpp
  unit/test_serial_transport.cpp
  unit/test_stable_link.cpp
  unit/test_benchmark.cpp
  unit/test_capture.cpp
  unit/test_replay.cpp
  unit/test_responder.cpp
  unit/test_rules_compile.cpp
  unit/test_rules_machine.cpp
  unit/test_rules_parse.cpp
  unit/test_rules_random.cpp
  unit/test_rules_scheduler.cpp
  unit/test_studio.cpp
  unit/test_studio_reopen.cpp
  unit/test_studio_links.cpp
  unit/test_studio_monitor_add.cpp
  unit/test_studio_options.cpp
  unit/test_studio_rules.cpp
  unit/test_studio_sources.cpp
  unit/test_studio_targets.cpp
  unit/test_tool_paths.cpp
  unit/test_trace_recorder.cpp
  unit/test_tx_order.cpp
  unit/test_update_feed.cpp
  unit/test_update_select.cpp
  unit/test_update_version.cpp
  unit/test_virtual_ports.cpp
  unit/test_vsscom_core.cpp)

# Cases that need a platform API or expect platform-specific results live in
# unit/platform/<os>/ and are compiled only there.
if(WIN32)
  list(APPEND VSS_UNIT_TEST_SOURCES
    unit/platform/windows/test_agent_transport_windows.cpp
    unit/platform/windows/test_control_storage_windows.cpp
    unit/platform/windows/test_driver_client_windows.cpp
    unit/platform/windows/test_helper_windows.cpp
    unit/platform/windows/test_io_thread_windows.cpp
    unit/platform/windows/test_machine_windows.cpp
    unit/platform/windows/test_license_locations_windows.cpp
    unit/platform/windows/test_manifest_windows.cpp
    unit/platform/windows/test_plugin_access_windows.cpp
    unit/platform/windows/test_plugin_install_windows.cpp
    unit/platform/windows/test_plugin_locations_windows.cpp
    unit/platform/windows/test_ports_windows.cpp
    unit/platform/windows/test_timer_period_windows.cpp)
elseif(UNIX)
  list(APPEND VSS_UNIT_TEST_SOURCES unit/platform/posix/test_ports_posix.cpp
    unit/platform/posix/test_agent_transport_posix.cpp
    unit/platform/posix/test_control_storage_posix.cpp
    unit/platform/posix/test_machine_posix.cpp
    unit/platform/posix/test_license_locations_posix.cpp
    unit/platform/posix/test_permissions_posix.cpp
    unit/platform/posix/test_plugin_access_posix.cpp
    unit/platform/posix/test_plugin_install_posix.cpp
    unit/platform/posix/test_plugin_locations_posix.cpp)
  # The folders differ between Linux and macOS, so each has its own file.
  if(APPLE)
    list(APPEND VSS_UNIT_TEST_SOURCES
      unit/platform/macos/test_license_locations_macos.cpp
      unit/platform/macos/test_machine_macos.cpp
      unit/platform/macos/test_plugin_locations_macos.cpp)
  else()
    list(APPEND VSS_UNIT_TEST_SOURCES
      unit/platform/linux/test_license_locations_linux.cpp
      unit/platform/linux/test_machine_linux.cpp
      unit/platform/linux/test_plugin_locations_linux.cpp
      unit/platform/linux/test_prompt_ack_linux.cpp)
  endif()
endif()

# The commands of vss_license, run in the test process.
if(TARGET vss_license_tool)
  list(APPEND VSS_UNIT_TEST_SOURCES unit/test_license_tool.cpp)
  if(WIN32)
    list(APPEND VSS_UNIT_TEST_SOURCES
      unit/platform/windows/test_license_tool_windows.cpp)
  elseif(UNIX)
    list(APPEND VSS_UNIT_TEST_SOURCES
      unit/platform/posix/test_license_tool_posix.cpp)
  endif()
endif()

# `vss_cli licence`, run in the test process with folders the test made.
if(TARGET vss_cli_licence)
  list(APPEND VSS_UNIT_TEST_SOURCES unit/test_cli_licence.cpp)
endif()

# `vss_cli debug ...` run in the test's own process, against a debug server of
# the test's own.
if(TARGET vss_cli_debug)
  list(APPEND VSS_UNIT_TEST_SOURCES unit/test_debug_cli.cpp)
endif()

# `vss_cli control ...` run in the test's own process, against a gateway of the
# test's own, and what it leaves on disk read back as another program would.
if(TARGET vss_cli_control)
  list(APPEND VSS_UNIT_TEST_SOURCES unit/test_control_cli_out.cpp
    unit/test_cli_mcp.cpp)
  if(WIN32)
    list(APPEND VSS_UNIT_TEST_SOURCES
      unit/platform/windows/test_control_cli_out_windows.cpp)
  else()
    list(APPEND VSS_UNIT_TEST_SOURCES
      unit/platform/posix/test_control_cli_out_posix.cpp)
  endif()
endif()

if(VSS_BUILD_PLUGINS)
  list(APPEND VSS_UNIT_TEST_SOURCES unit/test_board_flasher.cpp)
endif()

add_executable(vss_unit_tests ${VSS_UNIT_TEST_SOURCES})
if(VSS_BUILD_PLUGINS)
  target_link_libraries(vss_unit_tests PRIVATE board_flasher_simulated)
endif()
if(TARGET vss_license_tool)
  target_link_libraries(vss_unit_tests PRIVATE vss_license_tool)
endif()
if(TARGET vss_cli_licence)
  target_link_libraries(vss_unit_tests PRIVATE vss_cli_licence)
endif()
target_include_directories(vss_unit_tests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/framework
  ${CMAKE_CURRENT_SOURCE_DIR}/support
  # The private headers of the control library, for the tests of its files.
  ${PROJECT_SOURCE_DIR}/libs/vss_control/src
  # tx_order.hpp of the ports library, for the test of the break and write marks.
  ${PROJECT_SOURCE_DIR}/libs/vss_ports/src
  # reconnector.hpp of the studio library, for a loss at a chosen moment.
  ${PROJECT_SOURCE_DIR}/libs/vss_studio/src
  # replay_inputs.hpp and perf_common.hpp, which test_tool_paths.cpp exercises.
  ${CMAKE_CURRENT_SOURCE_DIR}/fuzz
  ${PROJECT_SOURCE_DIR}/perf)
target_link_libraries(vss_unit_tests PRIVATE vss_studio vss_testkit vsscom_core
  vss_agent_proto vss_agent_core vss_plugin vss_plugin_host vss_machine vss_rules
  vss_control_proto vss_control_core vss_debug vss_trace vss_license_test_keys
  vss_update Vss::BoostJson Vss::Monocypher vss_licence_reader)
if(TARGET vss_cli_control)
  target_link_libraries(vss_unit_tests PRIVATE vss_cli_control)
endif()
if(TARGET vss_cli_debug)
  target_link_libraries(vss_unit_tests PRIVATE vss_cli_debug)
endif()
if(WIN32)
  # public.h of the driver and the helper protocol, for the protocol tests.
  target_include_directories(vss_unit_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/drivers/windows)
endif()
target_compile_definitions(vss_unit_tests PRIVATE
  VSS_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
  # The licence test vectors a plugin author is given, which the tests read
  # where they are.
  VSS_LICENCE_VECTORS_DIR="${PROJECT_SOURCE_DIR}/sdk/licence-reader/vectors")
vss_set_warnings(vss_unit_tests)
vss_enable_coverage(vss_unit_tests)

# Writes the licence test vectors of sdk/licence-reader/vectors. A test tool:
# it signs with the published test key only and is in no package.
add_executable(vss_licence_vectors support/licence_vectors.cpp
  support/licence_vectors_main.cpp)
target_include_directories(vss_licence_vectors PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(vss_licence_vectors PRIVATE vss_license_test_keys
  Vss::Monocypher)
vss_set_warnings(vss_licence_vectors)

add_test(NAME unit COMMAND vss_unit_tests
  --verbose --junit=${CMAKE_BINARY_DIR}/unit-tests.xml)
set_tests_properties(unit PROPERTIES TIMEOUT 300)

set(VSS_SYSTEM_TEST_SOURCES
  framework/main.cpp
  system/test_system_bus.cpp
  system/test_system_listen.cpp
  system/test_system_rfc2217_client.cpp
  system/test_system_proxy_latency.cpp
  system/test_system_station_rules.cpp
  system/test_system_serial.cpp
  system/test_system_tcp.cpp
  system/test_system_udp.cpp)

# The vport tests start vss_cli as a separate process, the way a script does.
if(NOT WIN32 AND TARGET vss_cli)
  list(APPEND VSS_SYSTEM_TEST_SOURCES system/test_system_vport.cpp)
endif()

# The tests that start vss_cli (the plugin list) and vss_agent (the agent) as
# separate processes run on every system. CMake chooses the file that knows
# how to start one.
if(TARGET vss_cli)
  list(APPEND VSS_SYSTEM_TEST_SOURCES system/test_system_plugin_cli.cpp
    system/test_system_cli.cpp system/test_system_licence_cli.cpp
    system/test_system_doc_examples.cpp)
  if(WIN32)
    list(APPEND VSS_SYSTEM_TEST_SOURCES
      support/platform/windows/child_process_windows.cpp)
  else()
    list(APPEND VSS_SYSTEM_TEST_SOURCES
      support/platform/posix/child_process_posix.cpp)
  endif()
endif()
if(TARGET vss_agent AND TARGET vss_cli)
  list(APPEND VSS_SYSTEM_TEST_SOURCES system/test_system_agent.cpp)
endif()

# The control tests start vss_gate beside them.
if(TARGET vss_agent AND TARGET vss_cli AND TARGET vss_gate)
  list(APPEND VSS_SYSTEM_TEST_SOURCES system/test_system_control.cpp
    system/test_system_plugin_control_point.cpp
    system/test_system_plugin_control_relay_gateway.cpp)
endif()

# The plugin process tests start vss_test_plugin, a program that does what
# its arguments say: what a plugin does that behaves, and what one does that
# does not. CMake chooses the files that know each system.
add_executable(vss_test_plugin
  plugin/vss_test_plugin/main.cpp
  plugin/vss_test_plugin/serve.cpp)
target_include_directories(vss_test_plugin PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/plugin/vss_test_plugin)
target_compile_features(vss_test_plugin PRIVATE cxx_std_23)
target_link_libraries(vss_test_plugin PRIVATE vss_plugin)
vss_set_warnings(vss_test_plugin)
# A build with the address sanitiser of MSVC needs its runtime library when
# the program starts. A plugin is started with an environment of its own, so
# the library is not found through PATH as it is for the other programs:
# it is put beside the test plugin.
if(MSVC AND ICL_SANITIZERS MATCHES "address")
  get_filename_component(_vss_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  add_custom_command(TARGET vss_test_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_vss_compiler_dir}/clang_rt.asan_dynamic-x86_64.dll"
            "$<TARGET_FILE_DIR:vss_test_plugin>"
    VERBATIM)
endif()
list(APPEND VSS_SYSTEM_TEST_SOURCES
  system/test_system_plugin_bundle.cpp
  system/test_system_plugin_capture.cpp
  system/test_system_plugin_device_point.cpp
  system/test_system_plugin_engine_point.cpp
  system/test_system_plugin_fixture_point.cpp
  system/test_system_plugin_control_relay.cpp
  system/test_system_plugin_generator.cpp
  system/test_system_plugin_decoder.cpp
  system/test_system_plugin_instances.cpp
  system/test_system_plugin_licence_point.cpp
  system/test_system_plugin_panel_point.cpp
  system/test_system_plugin_process.cpp
  system/test_system_plugin_recording.cpp
  system/test_system_plugin_remote.cpp
  system/test_system_plugin_runner.cpp
  system/test_system_plugin_timeline.cpp
  system/test_system_plugin_trigger_point.cpp
  system/test_system_plugin_secret.cpp
  system/test_system_plugin_service.cpp
  system/test_system_plugin_start_plan.cpp)
# `vss_cli plugin run` starts the program as a child process.
if(TARGET vss_cli)
  list(APPEND VSS_SYSTEM_TEST_SOURCES system/test_system_plugin_run_cli.cpp)
endif()
if(WIN32)
  target_sources(vss_test_plugin PRIVATE
    plugin/vss_test_plugin/platform/windows/platform_windows.cpp)
  # For the flag that tries a TCP connection.
  target_link_libraries(vss_test_plugin PRIVATE ws2_32)
  list(APPEND VSS_SYSTEM_TEST_SOURCES
    support/platform/windows/native_io_windows.cpp)
else()
  target_sources(vss_test_plugin PRIVATE
    plugin/vss_test_plugin/platform/posix/platform_posix.cpp)
  list(APPEND VSS_SYSTEM_TEST_SOURCES
    support/platform/posix/native_io_posix.cpp)
endif()

if(VSS_BUILD_PLUGINS)
  list(APPEND VSS_SYSTEM_TEST_SOURCES system/test_system_boards_plugin.cpp)
endif()

add_executable(vss_system_tests ${VSS_SYSTEM_TEST_SOURCES})
if(VSS_BUILD_PLUGINS)
  target_link_libraries(vss_system_tests PRIVATE vss_plugin_boards_core
    board_flasher_simulated)
  # One test starts the program itself.
  add_dependencies(vss_system_tests vss_plugin_boards)
  target_compile_definitions(vss_system_tests PRIVATE
    VSS_BOARDS_PLUGIN_FOLDER="${CMAKE_BINARY_DIR}/plugins/com.iainchesworthlabs.boards")
endif()
target_include_directories(vss_system_tests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/framework
  ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(vss_system_tests PRIVATE vss_studio vss_testkit
  Vss::BoostJson)
if(TARGET vss_cli)
  # The plugin tests make signed plugins with a test key.
  target_link_libraries(vss_system_tests PRIVATE Vss::plugin Vss::license
    vss_license_test_keys)
endif()
vss_set_warnings(vss_system_tests)
vss_enable_coverage(vss_system_tests)

add_dependencies(vss_system_tests vss_test_plugin)
target_link_libraries(vss_system_tests PRIVATE vss_plugin_host
  vss_license_test_keys)
# The name of the runtime library that must sit beside a copy of the test
# plugin (see the address sanitiser block above), or empty when none is needed.
if(MSVC AND ICL_SANITIZERS MATCHES "address")
  set(_vss_test_plugin_runtime "clang_rt.asan_dynamic-x86_64.dll")
else()
  set(_vss_test_plugin_runtime "")
endif()
target_compile_definitions(vss_system_tests PRIVATE
  VSS_TEST_PLUGIN_PROGRAM="$<TARGET_FILE:vss_test_plugin>"
  VSS_TEST_PLUGIN_RUNTIME="${_vss_test_plugin_runtime}")

add_test(NAME system COMMAND vss_system_tests
  --verbose --junit=${CMAKE_BINARY_DIR}/system-tests.xml)
set_tests_properties(system PROPERTIES TIMEOUT 600)
if(VSS_BUILD_PLUGINS AND TARGET vss_cli)
  # The folder a person installs is whole: the manifest is right and names the
  # program file as it is on this system. The command ends with an error for
  # any unsigned plugin, so its text is looked at.
  add_test(NAME boards_plugin_folder COMMAND vss_cli plugin verify
    "${CMAKE_BINARY_DIR}/plugins/com.iainchesworthlabs.boards")
  set_tests_properties(boards_plugin_folder PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "Trust: +Unsigned")
endif()
if(NOT WIN32 AND TARGET vss_cli)
  add_dependencies(vss_system_tests vss_cli)
  target_compile_definitions(vss_system_tests PRIVATE
    VSS_CLI_PATH="$<TARGET_FILE:vss_cli>")
endif()

if(TARGET vss_cli)
  add_dependencies(vss_system_tests vss_cli)
  # The command line parser and the devices JSON, which test_system_cli.cpp
  # calls as well as running the program.
  target_link_libraries(vss_system_tests PRIVATE vss_cli_core)
  target_compile_definitions(vss_system_tests PRIVATE
    VSS_CLI_PROGRAM="$<TARGET_FILE:vss_cli>"
    # The pages test_system_doc_examples.cpp reads the examples from.
    VSS_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs")
endif()

if(TARGET vss_agent AND TARGET vss_cli)
  add_dependencies(vss_system_tests vss_agent vss_cli)
  target_link_libraries(vss_system_tests PRIVATE vss_agent_core)
  target_compile_definitions(vss_system_tests PRIVATE
    VSS_AGENT_PROGRAM="$<TARGET_FILE:vss_agent>"
    VSS_AGENT_CLI_PROGRAM="$<TARGET_FILE:vss_cli>")
endif()

if(TARGET vss_agent AND TARGET vss_cli AND TARGET vss_gate)
  add_dependencies(vss_system_tests vss_gate)
  target_link_libraries(vss_system_tests PRIVATE vss_control_core)
  target_compile_definitions(vss_system_tests PRIVATE
    VSS_GATE_PROGRAM="$<TARGET_FILE:vss_gate>")
endif()

add_subdirectory(fuzz)

# The timing benchmark measures the engine's timers and a round trip to the
# agent. It is built with the tests and is not registered with CTest, because
# a time must never decide whether a change passes. Run it by hand:
#   vss_timing_bench --verbose
if(TARGET vss_agent)
  set(VSS_TIMING_BENCH_SOURCES framework/main.cpp bench/test_timing_bench.cpp)
  if(WIN32)
    list(APPEND VSS_TIMING_BENCH_SOURCES
      support/platform/windows/child_process_windows.cpp
      bench/platform/windows/precise_wait_windows.cpp)
  else()
    list(APPEND VSS_TIMING_BENCH_SOURCES
      support/platform/posix/child_process_posix.cpp
      bench/platform/posix/precise_wait_posix.cpp)
  endif()
  add_executable(vss_timing_bench ${VSS_TIMING_BENCH_SOURCES})
  target_include_directories(vss_timing_bench PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/bench
    ${CMAKE_CURRENT_SOURCE_DIR}/framework
    ${CMAKE_CURRENT_SOURCE_DIR}/support)
  target_link_libraries(vss_timing_bench PRIVATE vss_studio vss_testkit
    vss_agent_core)
  if(WIN32)
    # timeBeginPeriod and timeEndPeriod, for the timer_period_scope.
    target_link_libraries(vss_timing_bench PRIVATE winmm)
  endif()
  add_dependencies(vss_timing_bench vss_agent)
  target_compile_definitions(vss_timing_bench PRIVATE
    VSS_AGENT_PROGRAM="$<TARGET_FILE:vss_agent>")
  vss_set_warnings(vss_timing_bench)
endif()

# How long Studio holds the bytes it relays, idle and on a busy computer. A
# measurement too, so CTest does not run it. Run it by hand:
#   vss_relay_bench --load=32 --viewer
set(VSS_RELAY_BENCH_SOURCES bench/relay_bench.cpp)
if(WIN32)
  list(APPEND VSS_RELAY_BENCH_SOURCES
    bench/platform/windows/measuring_thread_windows.cpp
    bench/platform/windows/precise_wait_windows.cpp)
else()
  list(APPEND VSS_RELAY_BENCH_SOURCES
    bench/platform/posix/measuring_thread_posix.cpp
    bench/platform/posix/precise_wait_posix.cpp)
endif()
add_executable(vss_relay_bench ${VSS_RELAY_BENCH_SOURCES})
target_include_directories(vss_relay_bench PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/bench)
target_link_libraries(vss_relay_bench PRIVATE vss_studio)
if(WIN32)
  # timeBeginPeriod and timeEndPeriod, for the timer_period_scope.
  target_link_libraries(vss_relay_bench PRIVATE winmm)
endif()
vss_set_warnings(vss_relay_bench)

# A packaging smoke test: the public headers compile on their own.
add_executable(vss_header_selftest compile/header_selftest.cpp)
target_link_libraries(vss_header_selftest PRIVATE vss_studio vss_testkit
  vss_agent_proto vss_agent_core vss_plugin vss_plugin_host vss_rules vss_control_proto vss_control_core
  vss_license_test_keys vss_update)
vss_set_warnings(vss_header_selftest)
add_test(NAME headers COMMAND vss_header_selftest)

# The version every build carries: how it is written, and what the stamp makes
# of a throwaway git history. Git is optional; without it only the writing is
# checked.
find_package(Git QUIET)
add_test(NAME version_stamp
  COMMAND ${CMAKE_COMMAND}
    -DSOURCE_ROOT=${PROJECT_SOURCE_DIR}
    -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
    -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/version_stamp
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/test_version_stamp.cmake)
set_tests_properties(version_stamp PROPERTIES TIMEOUT 120)

# The VM harness is checked against a stand-in for vmrun, so no VM is needed.
# PowerShell 7 is on every hosted runner and optional elsewhere.
find_program(VSS_PWSH NAMES pwsh)
if(VSS_PWSH)
  add_test(NAME vm_harness
    COMMAND ${VSS_PWSH} -NoProfile -File
            ${PROJECT_SOURCE_DIR}/tools/vm/test-vmrun.ps1)
  set_tests_properties(vm_harness PROPERTIES TIMEOUT 120)

  # The VMX builder runs in its dry-run mode. The answer disc is built with IMAPI2,
  # so its test is for Windows only.
  add_test(NAME vm_builder
    COMMAND ${VSS_PWSH} -NoProfile -File
            ${PROJECT_SOURCE_DIR}/tools/vm/test-vm.ps1)
  set_tests_properties(vm_builder PROPERTIES TIMEOUT 120)
  add_test(NAME vm_guest_cell
    COMMAND ${VSS_PWSH} -NoProfile -File
            ${PROJECT_SOURCE_DIR}/tools/vm/test-guest-cell.ps1)
  set_tests_properties(vm_guest_cell PROPERTIES TIMEOUT 180)
  add_test(NAME vm_credentials
    COMMAND ${VSS_PWSH} -NoProfile -File
            ${PROJECT_SOURCE_DIR}/tools/vm/test-credentials.ps1)
  set_tests_properties(vm_credentials PROPERTIES TIMEOUT 120)
  if(WIN32)
    add_test(NAME vm_seed
      COMMAND ${VSS_PWSH} -NoProfile -File
              ${PROJECT_SOURCE_DIR}/tools/vm/test-seed.ps1)
    set_tests_properties(vm_seed PROPERTIES TIMEOUT 180)
  endif()
endif()

# A sanitizer build runs several times slower than a plain one (ThreadSanitizer five to fifteen
# times), so the fixed per-test timeouts below would fail a run that is only slow. At the end of
# this directory, whatever was added above or by a later change, every test's TIMEOUT is multiplied.
set(VSS_SANITIZER_TIMEOUT_FACTOR 5 CACHE STRING
  "Multiplier for the test timeouts in a build with ICL_SANITIZERS")
function(vss_scale_test_timeouts)
  get_directory_property(_vss_tests TESTS)
  foreach(_vss_test IN LISTS _vss_tests)
    get_test_property(${_vss_test} TIMEOUT _vss_timeout)
    if(_vss_timeout)
      math(EXPR _vss_timeout "${_vss_timeout} * ${VSS_SANITIZER_TIMEOUT_FACTOR}")
      set_tests_properties(${_vss_test} PROPERTIES TIMEOUT ${_vss_timeout})
    endif()
  endforeach()
endfunction()
if(ICL_SANITIZERS)
  cmake_language(DEFER CALL vss_scale_test_timeouts)
endif()

# The GUI tests set PATH=${VSS_QT_BIN_DIR};$ENV{PATH}, but ENVIRONMENT is a
# list, so the semicolon ends the entry and PATH is the Qt directory alone. That is
# enough for Qt, and not for the MSVC AddressSanitizer runtime DLL, which lives in
# the compiler's directory. Put that directory in the same entry, with the
# semicolon escaped so that it stays inside it.
if(MSVC AND ICL_SANITIZERS AND VSS_QT_BIN_DIR)
  get_filename_component(_vss_asan_dll_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  set(VSS_QT_BIN_DIR "${VSS_QT_BIN_DIR}\\;${_vss_asan_dll_dir}")
endif()

if(TARGET vss_gui)
  # The offscreen plugin needs an explicit font directory on Windows; the
  # clipping walk cannot measure text without one.
  set(VSS_QT_FONT_ENV "")
  if(WIN32 AND EXISTS "C:/Windows/Fonts")
    set(VSS_QT_FONT_ENV "QT_QPA_FONTDIR=C:/Windows/Fonts;")
  endif()
  add_test(NAME gui_selftest COMMAND vss_gui --selftest)
  set_tests_properties(gui_selftest PROPERTIES
    TIMEOUT 240
    ENVIRONMENT "${VSS_QT_FONT_ENV}QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")

  # The same walk at 200 percent scale: text has to grow without clipping and
  # every control must stay reachable.  Qt applies the scale before the first
  # window exists, which a runtime font change cannot do for token fonts.
  add_test(NAME gui_selftest_200 COMMAND vss_gui --selftest)
  set_tests_properties(gui_selftest_200 PROPERTIES
    TIMEOUT 300
    ENVIRONMENT "${VSS_QT_FONT_ENV}QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=2;QT_FONT_DPI=192;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")

  # --render is read before the command-line parser runs, and the parser must
  # accept it too: it once stopped Studio with "Unknown option 'render'".
  # --version leaves before any window is made.
  add_test(NAME gui_render_option COMMAND vss_gui --render=software --version)
  add_test(NAME gui_render_option_spaced
    COMMAND vss_gui --render hardware --version)
  set_tests_properties(gui_render_option gui_render_option_spaced PROPERTIES
    TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# The backend tests exist only when Qt and the tests are both enabled.
if(TARGET vss_gui_backend_tests)
  add_test(NAME gui_backend COMMAND vss_gui_backend_tests --verbose)
  set_tests_properties(gui_backend PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# Language choice and layout direction.
if(TARGET vss_gui_language_tests)
  add_test(NAME gui_language COMMAND vss_gui_language_tests --verbose)
  set_tests_properties(gui_language PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# The update service, driven with fakes. No test makes a request.
if(TARGET vss_gui_updates_tests)
  add_test(NAME gui_updates COMMAND vss_gui_updates_tests --verbose)
  set_tests_properties(gui_updates PROPERTIES
    TIMEOUT 120
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# Journey tests send key and mouse events to the real window.
if(TARGET vss_gui_journey_tests)
  add_test(NAME gui_journeys COMMAND vss_gui_journey_tests --verbose)
  set_tests_properties(gui_journeys PROPERTIES
    LABELS ui
    RUN_SERIAL TRUE
    TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# The UI suite: journeys driven only by simulated input (docs/testing.md).
# One program, one CTest entry per group, so each has its own timeout and can
# be run alone. RUN_SERIAL keeps CTest from starting any other test beside a
# GUI test: on Windows the settings, the clipboard and the window station are
# shared between processes, and a GUI test that waits for a window needs the
# machine quiet. The programs keep their QSettings in a directory of their own.
# VSS_UI_BUDGET_MS is how long the GUI thread may be blocked inside one step.
if(TARGET vss_gui_ui_tests)
  set(VSS_UI_ENV
    "${VSS_QT_FONT_ENV}QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
  set(VSS_UI_ENV
    "${VSS_UI_ENV};VSS_UI_FAILURE_DIR=${CMAKE_BINARY_DIR}/ui-test-failures")
  # The budgets in ui-tests/perf_budgets.json are for a release build. A debug
  # build, or one with sanitizers or coverage, is slower by a known factor, so
  # the budget is multiplied by it. A loose budget still fails a journey that
  # freezes.
  if(ICL_SANITIZERS MATCHES "thread")
    set(VSS_UI_BUDGET_SCALE 25)
  elseif(ICL_SANITIZERS)
    set(VSS_UI_BUDGET_SCALE 6)
  elseif(VSS_COVERAGE)
    set(VSS_UI_BUDGET_SCALE 60)
  elseif(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    set(VSS_UI_BUDGET_SCALE 1)
  else()
    set(VSS_UI_BUDGET_SCALE 12)
  endif()
  # An Intel Mac on a CI runner is about twice as slow as the machine the
  # budgets were measured on, and the journey that goes over is a different one
  # on each run. The factor is on top of the one above.
  if(APPLE AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
    math(EXPR VSS_UI_BUDGET_SCALE "${VSS_UI_BUDGET_SCALE} * 3")
  endif()
  set(VSS_UI_ENV "${VSS_UI_ENV};VSS_UI_BUDGET_SCALE=${VSS_UI_BUDGET_SCALE}")
  foreach(group simple advanced edge actions engine setup)
    add_test(NAME ui_${group}
      COMMAND vss_gui_ui_tests --verbose --filter=${group}:)
    set(_labels ui ui-${group})
    set_tests_properties(ui_${group} PROPERTIES
      LABELS "${_labels}"
      TIMEOUT 900
      RUN_SERIAL TRUE
      ENVIRONMENT
        "${VSS_UI_ENV};VSS_UI_PERF_REPORT=${CMAKE_BINARY_DIR}/ui-test-perf/${group}.csv")
  endforeach()
  # The Pro journeys, when they are built. VSS_UI_PRO_PLUGINS comes from the
  # environment of the run; without it every journey skips.
  if(VSS_UI_PRO_JOURNEYS)
    add_test(NAME ui_pro
      COMMAND vss_gui_ui_tests --verbose --filter=pro:)
    set_tests_properties(ui_pro PROPERTIES
      LABELS "ui;ui-pro"
      TIMEOUT 900
      RUN_SERIAL TRUE
      ENVIRONMENT
        "${VSS_UI_ENV};VSS_UI_PERF_REPORT=${CMAKE_BINARY_DIR}/ui-test-perf/pro.csv")
  endif()
  # The edge cases again at 200 percent scale, where text is twice as large.
  add_test(NAME ui_edge_200
    COMMAND vss_gui_ui_tests --verbose --filter=edge:)
  set_tests_properties(ui_edge_200 PROPERTIES
    LABELS "ui;ui-edge"
    TIMEOUT 900
    RUN_SERIAL TRUE
    ENVIRONMENT
      "${VSS_UI_ENV};QT_SCALE_FACTOR=2;QT_FONT_DPI=192;VSS_UI_PERF_REPORT=${CMAKE_BINARY_DIR}/ui-test-perf/edge-200.csv")
endif()

# Theme and widget tests need a QApplication but stay offscreen.
if(TARGET vss_gui_theme_tests)
  add_test(NAME gui_theme COMMAND vss_gui_theme_tests --verbose)
  set_tests_properties(gui_theme PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")

  # The same tests at 200 percent scale, where icons were once clipped.
  add_test(NAME gui_theme_200 COMMAND vss_gui_theme_tests --verbose)
  set_tests_properties(gui_theme_200 PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=2;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

if(TARGET vss_gui_shell_tests)
  add_test(NAME gui_shell COMMAND vss_gui_shell_tests --verbose)
  # The shell suite carries the frame, the actions, the update screens and the
  # plugin surfaces, and each case makes a window of its own.  It has grown
  # past what it needed when it was set, so the bound is wider here; it is
  # still a hang detector, not a budget.
  set_tests_properties(gui_shell PROPERTIES
    TIMEOUT 420
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# Simple mode: setups, job forms and setup pages.
if(TARGET vss_gui_simple_tests)
  add_test(NAME gui_simple COMMAND vss_gui_simple_tests --verbose)
  set_tests_properties(gui_simple PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# Ports, Inspector, Send and Monitor models and panels.
if(TARGET vss_gui_panes_tests)
  add_test(NAME gui_panes COMMAND vss_gui_panes_tests --verbose)
  set_tests_properties(gui_panes PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

if(TARGET vss_gui_topology_tests)
  add_test(NAME gui_topology COMMAND vss_gui_topology_tests --verbose)
  set_tests_properties(gui_topology PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# Advanced tools need a QApplication; every case runs offscreen.
if(TARGET vss_gui_advanced_tests)
  add_test(NAME gui_advanced COMMAND vss_gui_advanced_tests --verbose)
  set_tests_properties(gui_advanced PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

if(TARGET vss_gui_support_tests)
  add_test(NAME gui_support COMMAND vss_gui_support_tests --verbose)
  set_tests_properties(gui_support PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# The GPU canvas on the real screen. A window presented through the graphics
# API is not in grab(), so only this check sees a window that stays blank (the
# white window of 0.1.0-rc.4). It needs a desktop to draw on, which a Windows
# session always has, so it runs on Windows only. It reports itself skipped
# (77) when the window is covered or the screen cannot be read.
if(TARGET vss_gui_present_check AND WIN32)
  add_test(NAME gui_present COMMAND vss_gui_present_check)
  set_tests_properties(gui_present PROPERTIES
    LABELS ui
    RUN_SERIAL TRUE
    SKIP_RETURN_CODE 77
    TIMEOUT 60
    ENVIRONMENT "PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# Connect, share, network and template dialogs (WP6).
if(TARGET vss_gui_dialogs_tests)
  add_test(NAME gui_dialogs COMMAND vss_gui_dialogs_tests --verbose)
  set_tests_properties(gui_dialogs PROPERTIES
    TIMEOUT 240
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()
if(TARGET vss_gui_flows_tests)
  add_test(NAME gui_flows COMMAND vss_gui_flows_tests --verbose)
  set_tests_properties(gui_flows PROPERTIES
    TIMEOUT 180
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PATH=${VSS_QT_BIN_DIR};$ENV{PATH}")
endif()

# The matrix tools are checked without a built program; Python is optional.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  add_test(NAME matrix_tools
    COMMAND ${Python3_EXECUTABLE} -m unittest discover
            -s ${PROJECT_SOURCE_DIR}/tools/matrix -p "test_*.py")
  set_tests_properties(matrix_tools PROPERTIES TIMEOUT 120)
endif()

# vss_gui must belong to the Windows subsystem: a console-subsystem program gets
# a console window whenever it is not started from a terminal. This reads the
# PE header, so it needs no desktop session.
if(WIN32 AND TARGET vss_gui AND Python3_FOUND)
  add_test(NAME gui_subsystem
    COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check_pe_subsystem.py
            $<TARGET_FILE:vss_gui> windows)
  set_tests_properties(gui_subsystem PROPERTIES TIMEOUT 30)
endif()
