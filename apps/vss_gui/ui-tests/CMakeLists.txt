# SPDX-License-Identifier: GPL-3.0-or-later
#
# UI tests: journeys that drive the real window with QTest mouse and key
# events, a few at a time, as a person does. gui_journeys is the original
# handful; vss_gui_ui_tests is the suite described in docs/testing.md. Both use
# the in-tree framework; QTest supplies only the input simulation.
#

add_executable(vss_gui_journey_tests
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/shell/tests/main.cpp
  test_journeys.cpp)

target_include_directories(vss_gui_journey_tests PRIVATE
  ${CMAKE_SOURCE_DIR}/tests/framework)
target_compile_definitions(vss_gui_journey_tests PRIVATE QT_NO_KEYWORDS)
target_link_libraries(vss_gui_journey_tests PRIVATE
  vss_gui_backend
  vss_gui_shell
  vss_gui_flows
  Vss::studio
  Qt6::Widgets
  Qt6::Test)
vss_set_warnings(vss_gui_journey_tests)

# The suite. One program, several CTest entries: each entry runs the journeys
# whose names start with one prefix (see tests/CMakeLists.txt).
# The platform's part of the harness (CPU time, crash hooks, fonts).
if(WIN32)
  set(VSS_UI_PLATFORM_SOURCE platform/ui_platform_windows.cpp)
else()
  set(VSS_UI_PLATFORM_SOURCE platform/ui_platform_posix.cpp)
endif()

add_executable(vss_gui_ui_tests
  ui_main.cpp
  ui_harness.cpp
  ${VSS_UI_PLATFORM_SOURCE}
  simple_steps.cpp
  advanced_steps.cpp
  test_simple_journeys.cpp
  test_advanced_journeys.cpp
  test_edge_journeys.cpp
  test_engine_journeys.cpp
  test_action_journeys.cpp
  test_setup_journeys.cpp)

target_include_directories(vss_gui_ui_tests PRIVATE
  ${CMAKE_SOURCE_DIR}/tests/framework
  ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(vss_gui_ui_tests PRIVATE QT_NO_KEYWORDS)
target_link_libraries(vss_gui_ui_tests PRIVATE
  vss_gui_backend
  vss_gui_shell
  vss_gui_flows
  Vss::studio
  Qt6::Widgets
  Qt6::Test)
# The stall budget of each journey, for a release build (docs/testing.md).
target_compile_definitions(vss_gui_ui_tests PRIVATE
  VSS_UI_BUDGETS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/perf_budgets.json")
vss_set_warnings(vss_gui_ui_tests)

# The `pro:` journeys (test_pro_journeys.cpp): the window on the real plugin
# host with the Pro plugins built from source. They name the published test
# key as the official plugin key and sign plugins and licences with it, so
# they are built only when asked for and never in a build that is packaged.
# VSS_UI_PRO_PLUGINS, at run time, names the folder of packaged plugins
# (tools/package_plugin.py --allow-test-keys in the Pro repository, from a
# build with VSSPRO_TRUST_TEST_KEYS=ON); without it the journeys skip.
option(VSS_UI_PRO_JOURNEYS
  "Build the UI journeys of the Pro plugins, which trust the test key" OFF)
if(VSS_UI_PRO_JOURNEYS)
  if(VSS_PACKAGE)
    message(FATAL_ERROR
      "VSS_UI_PRO_JOURNEYS trusts the test key and cannot be part of a "
      "packaged build (VSS_PACKAGE=ON).")
  endif()
  message(WARNING
    "VSS_UI_PRO_JOURNEYS=ON: the UI test program trusts the test key")
  target_sources(vss_gui_ui_tests PRIVATE pro_rig.cpp test_pro_journeys.cpp)
  target_include_directories(vss_gui_ui_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/tests/support)
  target_link_libraries(vss_gui_ui_tests PRIVATE Vss::license_test_keys)
endif()
