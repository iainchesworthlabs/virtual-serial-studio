# SPDX-License-Identifier: GPL-3.0-or-later
# The plugin "Boards": identifies, backs up and flashes ESP32 and Beken boards.
# The folder <build>/plugins/com.iainchesworthlabs.boards can be installed as it
# is: `vss_cli plugin install <folder> --allow-unsigned`.
#
# Studio accepts an id that starts with "com.virtualserialstudio." only with the
# official signature.  A build for a release has that id, and the release
# workflow signs its folder.  All other builds have the other id.
option(VSS_OFFICIAL_PLUGINS
  "Give the plugins the ids that need the official signature" OFF)
if(VSS_OFFICIAL_PLUGINS)
  set(VSS_BOARDS_ID "com.virtualserialstudio.boards")
else()
  set(VSS_BOARDS_ID "com.iainchesworthlabs.boards")
endif()
set(VSS_BOARDS_VERSION "1.0.0")

add_library(vss_plugin_boards_core STATIC
  board_names.cpp
  boards_plugin.cpp
  device_log.cpp
  device_port.cpp
  host_link.cpp)
target_compile_features(vss_plugin_boards_core PUBLIC cxx_std_23)
target_include_directories(vss_plugin_boards_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vss_plugin_boards_core
  PUBLIC vss_plugin board_flasher Vss::BoostJson)
target_compile_definitions(vss_plugin_boards_core PRIVATE
  VSS_BOARDS_ID="${VSS_BOARDS_ID}"
  VSS_BOARDS_VERSION="${VSS_BOARDS_VERSION}")
vss_set_warnings(vss_plugin_boards_core)

add_executable(vss_plugin_boards main.cpp)
if(WIN32)
  target_sources(vss_plugin_boards PRIVATE
    platform/windows/channel_windows.cpp)
else()
  target_sources(vss_plugin_boards PRIVATE platform/posix/channel_posix.cpp)
endif()
target_link_libraries(vss_plugin_boards PRIVATE vss_plugin_boards_core)
vss_set_warnings(vss_plugin_boards)

set(_vss_boards_folder "${CMAKE_BINARY_DIR}/plugins/${VSS_BOARDS_ID}")
set_target_properties(vss_plugin_boards PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${_vss_boards_folder}/bin")

# The manifest names the program file as it is on this system, and the one
# system that this build is for.
if(WIN32)
  set(_vss_boards_platform "windows")
elseif(APPLE)
  set(_vss_boards_platform "macos")
else()
  set(_vss_boards_platform "linux")
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
  string(APPEND _vss_boards_platform "-arm64")
else()
  string(APPEND _vss_boards_platform "-x64")
endif()
configure_file(plugin.json.in "${_vss_boards_folder}/plugin.json" @ONLY)
