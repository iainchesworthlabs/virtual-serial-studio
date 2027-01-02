# SPDX-License-Identifier: GPL-3.0-or-later
#
# Plugins: the manifest of a plugin, and the checks made on a plugin before
# any of its code runs. It starts no process. Its I/O is the load and save of
# the trust store, the reading of a plugin's directory and of the policy file,
# and asking who may write to a file (through vss_machine); the rest works on bytes it is given, so
# it can be tested and fuzzed alone. See docs/plugins.md.
#

add_library(vss_plugin
  src/access.cpp
  src/api_adapter.cpp
  src/api_capture.cpp
  src/api_codec.cpp
  src/api_decoder.cpp
  src/api_device.cpp
  src/api_engine.cpp
  src/api_file.cpp
  src/api_fixture.cpp
  src/api_generator.cpp
  src/api_instance.cpp
  src/api_licence.cpp
  src/api_modifier.cpp
  src/api_ops.cpp
  src/api_panel.cpp
  src/discover.cpp
  src/error.cpp
  src/hash.cpp
  src/install.cpp
  src/licence.cpp
  src/lifecycle.cpp
  src/locations.cpp
  src/manifest.cpp
  src/measure.cpp
  src/official_roots.cpp
  src/panel_view.cpp
  src/parameters.cpp
  src/policy.cpp
  src/protocol.cpp
  src/revocations.cpp
  src/session.cpp
  src/signature.cpp
  src/trust_store.cpp
  src/verify.cpp)
add_library(Vss::plugin ALIAS vss_plugin)

# The signed official key list is built into the library, so that a command
# line that checks a plugin has the list without a file to look for.  It is
# public keys only.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/keys/official-keys.json)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/keys/official-keys.json
  VSS_OFFICIAL_KEY_LIST)
configure_file(src/official_key_list.cpp.in
  ${CMAKE_CURRENT_BINARY_DIR}/official_key_list.cpp @ONLY)
target_sources(vss_plugin PRIVATE
  ${CMAKE_CURRENT_BINARY_DIR}/official_key_list.cpp)

target_include_directories(vss_plugin PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_include_directories(vss_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(vss_plugin PUBLIC cxx_std_23)
# The signed envelope and the Ed25519 check are the licence library's; a
# plugin signature is that envelope with a purpose of its own.  licence.hpp
# takes a licence status in its interface, so the licence library is public.
# protocol.hpp carries a message in the agent's frame, so the frame library is
# public too; it does not link this library back.  access.hpp names
# `vss::machine::write_access`, so the machine library is public.
target_link_libraries(vss_plugin PUBLIC vss_core Vss::agent_proto Vss::license
  Vss::machine
  PRIVATE Vss::BoostJson Vss::rules)

# Where the plugin folders and the policy file are is asked of the operating
# system.  CMake picks the files in src/platform/<windows|linux|macos>.  The
# product's folders and the check of who may write to a path are in
# vss_machine.
icl_platform_sources(vss_plugin)

vss_set_warnings(vss_plugin)
# boost::system::error_category deliberately has a non-virtual destructor and
# is meant to be derived from; GCC warns about the base anyway.
set_source_files_properties(src/error.cpp src/protocol.cpp PROPERTIES
  COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wno-non-virtual-dtor>")
vss_enable_coverage(vss_plugin)
vss_mark_coverage_subject(vss_plugin)
