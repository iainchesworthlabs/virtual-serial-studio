# SPDX-License-Identifier: GPL-3.0-or-later
# Throwaway, never to be merged: runs a plugin in the real plugin host without
# Studio's window, with the real serial devices.
add_executable(boards_bench main.cpp
  ${PROJECT_SOURCE_DIR}/apps/vss_gui/src/backend/plugin_device_owner.cpp)
target_compile_features(boards_bench PRIVATE cxx_std_23)
target_include_directories(boards_bench PRIVATE
  ${PROJECT_SOURCE_DIR}/apps/vss_gui/src/backend)
target_link_libraries(boards_bench PRIVATE vss_studio vss_plugin_host Vss::BoostJson)
