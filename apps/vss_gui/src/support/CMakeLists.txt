# SPDX-License-Identifier: GPL-3.0-or-later
#
# The support and system surfaces: setup check, troubleshooting, the
# support bundle, settings, About, keyboard shortcuts and the help index.
#

add_library(vss_gui_support STATIC
  about_dialog.cpp
  about_dialog.hpp
  account_id.hpp
  app_identity.cpp
  app_identity.hpp
  build_info.cpp
  build_info.hpp
  build_stamp.hpp
  bundle.cpp
  bundle.hpp
  analysis_strip.cpp
  analysis_strip.hpp
  bundle_settings_form.cpp
  bundle_settings_form.hpp
  check_row.cpp
  check_row.hpp
  console.hpp
  debug_access.cpp
  debug_access.hpp
  debug_access_panel.cpp
  debug_access_panel.hpp
  driver_setup_dialog.cpp
  driver_setup_dialog.hpp
  elevated_step.cpp
  elevated_step.hpp
  event_log.cpp
  event_log.hpp
  firewall_dialog.cpp
  firewall_dialog.hpp
  help_contents_dialog.cpp
  help_contents_dialog.hpp
  licence_dialog.cpp
  licence_dialog.hpp
  licence_text.cpp
  licence_text.hpp
  permission_dialog.cpp
  permission_dialog.hpp
  plugin_cards.cpp
  plugin_cards.hpp
  plugin_parts.cpp
  plugin_parts.hpp
  decoded_dialog.cpp
  decoded_dialog.hpp
  plugin_dialogs.cpp
  plugin_dialogs.hpp
  plugin_panel.cpp
  plugin_panel.hpp
  plugin_prompts.cpp
  plugin_prompts.hpp
  plugin_text.cpp
  plugin_text.hpp
  plugin_widgets.cpp
  plugin_widgets.hpp
  plugins_dialog.cpp
  plugins_dialog.hpp
  permission_rows.cpp
  permission_rows.hpp
  redact.cpp
  redact.hpp
  remote_dialog.cpp
  remote_dialog.hpp
  remote_model.cpp
  remote_model.hpp
  running_setup.cpp
  running_setup.hpp
  settings.cpp
  settings.hpp
  settings_dialog.cpp
  settings_dialog.hpp
  setup_check_dialog.cpp
  setup_check_dialog.hpp
  setup_facts.cpp
  setup_facts.hpp
  shortcuts_dialog.cpp
  sign_in_start.cpp
  sign_in_start.hpp
  stall_probe.cpp
  stall_probe.hpp
  shortcuts_dialog.hpp
  support_bundle_dialog.cpp
  support_bundle_dialog.hpp
  support_dialog.cpp
  support_dialog.hpp
  troubleshoot.cpp
  troubleshoot.hpp
  troubleshoot_dialog.cpp
  troubleshoot_dialog.hpp
  update_dialog.cpp
  update_dialog.hpp
  update_text.cpp
  update_text.hpp
  third_party.cpp
  third_party.hpp
  third_party.qrc
  zip_writer.cpp
  zip_writer.hpp)

# The sign-in entry, the account id and the rest that differs, one file per
# platform.
icl_platform_sources(vss_gui_support
  DIR ${CMAKE_CURRENT_SOURCE_DIR}/platform)

target_include_directories(vss_gui_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)

target_link_libraries(vss_gui_support PUBLIC
  vss_gui_language
  vss_gui_widgets
  vss_gui_backend
  vss_gui_profiling
  vss_gui_rendering
  vss_gui_updates
  Vss::debug
  Vss::machine
  Qt6::Widgets)
target_link_libraries(vss_gui_support PRIVATE Vss::BoostJson)

if(WIN32)
  target_link_libraries(vss_gui_support PRIVATE advapi32 shell32)
endif()

target_compile_features(vss_gui_support PUBLIC cxx_std_23)
target_compile_definitions(vss_gui_support PRIVATE QT_NO_KEYWORDS)
# The build identity, stamped before every build.
vss_add_build_info(vss_gui_support
  TEMPLATE ${CMAKE_CURRENT_SOURCE_DIR}/build_stamp.cpp.in
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/build_stamp.cpp)
set_target_properties(vss_gui_support PROPERTIES AUTOMOC ON)
vss_set_warnings(vss_gui_support)

add_subdirectory(tests)
