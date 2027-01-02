# SPDX-License-Identifier: BSD-2-Clause
#
# The board flashing library and its simulated chips.  The folder can be copied
# into another project and added there: it needs CMake 3.24, a C++17 compiler
# and Espressif's esp-serial-flasher, which is fetched unless
# BOARD_FLASHER_ESP_DIR names a copy of it.

cmake_minimum_required(VERSION 3.24)
if(NOT PROJECT_NAME)
  project(board_flasher LANGUAGES C CXX)
endif()

set(BOARD_FLASHER_ESP_DIR "" CACHE PATH
  "A copy of Espressif's esp-serial-flasher at the commit named in sdk/board-flasher/CMakeLists.txt")
# Of 2026, with the helper programs of esp-flasher-stub 2.1.0.
set(_board_flasher_commit 00a147df784c5556a89b6db6aa3c6f98dbe55961)

set(_esp_dir "${BOARD_FLASHER_ESP_DIR}")
if(NOT _esp_dir)
  include(FetchContent)
  # SOURCE_SUBDIR names a folder that does not exist, so its own build is left
  # out.
  FetchContent_Declare(esp_serial_flasher
    URL "https://github.com/espressif/esp-serial-flasher/archive/${_board_flasher_commit}.tar.gz"
    URL_HASH SHA256=6eb326cdcb3229a3fb1469b9a9ee3229b20c5d3e85d6fd706d15b00d07cbd4b2
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    SOURCE_SUBDIR board-flasher-sources-only)
  FetchContent_MakeAvailable(esp_serial_flasher)
  set(_esp_dir "${esp_serial_flasher_SOURCE_DIR}")
endif()

# A changed copy of it is built.  Nothing in the public headers is changed.
set(_esp_source "${CMAKE_CURRENT_BINARY_DIR}/esp-serial-flasher")
file(COPY "${_esp_dir}/src" "${_esp_dir}/include" "${_esp_dir}/private_include"
  DESTINATION "${_esp_source}")
# `1 << 31` is undefined for an int, and a build with sanitizers stops there.
file(READ "${_esp_dir}/src/esp_loader.c" _text)
string(REPLACE "(1 << 31)" "(1u << 31)" _text "${_text}")
file(WRITE "${_esp_source}/src/esp_loader.c" "${_text}")
# It packs its wire structures with an attribute of GCC, which MSVC does not
# know.
if(MSVC)
  foreach(_file private_include/protocol.h private_include/sip.h
                src/protocol_spi.c)
    file(READ "${_esp_dir}/${_file}" _text)
    string(REGEX REPLACE "typedef (struct|enum) __attribute__\\(\\(packed\\)\\)"
      "#pragma pack(1)\ntypedef \\1" _text "${_text}")
    file(WRITE "${_esp_source}/${_file}" "${_text}\n#pragma pack()\n")
  endforeach()
endif()

# Without the sources that burn eFuses, which can't be undone: nothing that is
# built on this library can do it by mistake.
set(_esp_sources
  md5_hash.c esp_loader.c esp_targets.c esp_loader_security.c
  protocol_serial.c protocol_uart.c protocol_spi.c protocol_sdio.c slip.c)
list(TRANSFORM _esp_sources PREPEND "${_esp_source}/src/")
file(GLOB _esp_stubs "${_esp_source}/src/stubs/*.c")

add_library(board_flasher_esp OBJECT ${_esp_sources} ${_esp_stubs})
target_include_directories(board_flasher_esp SYSTEM
  PUBLIC "${_esp_source}/include"
  PRIVATE "${_esp_source}/private_include")
target_compile_definitions(board_flasher_esp PRIVATE
  SERIAL_FLASHER_LOG_LEVEL=0 SERIAL_FLASHER_WRITE_BLOCK_RETRIES=3)
# MSVC takes its _Static_assert only as C11.
set_target_properties(board_flasher_esp PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
  POSITION_INDEPENDENT_CODE ON)
# Not our code, so its warnings are not ours to fix.
target_compile_options(board_flasher_esp PRIVATE
  $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)

add_library(board_flasher STATIC
  board_flasher.cpp beken.cpp esp.cpp find_chip.cpp program_file.cpp
  chips.hpp board_flasher.hpp program_file.hpp
  $<TARGET_OBJECTS:board_flasher_esp>)
add_library(board_flasher_simulated STATIC
  simulated_chip.cpp simulated_chip.hpp)
target_include_directories(board_flasher PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(board_flasher SYSTEM PRIVATE
  "${_esp_source}/include")
# For its MD5 sum.
target_include_directories(board_flasher_simulated SYSTEM PRIVATE
  "${_esp_source}/include" "${_esp_source}/private_include")
target_link_libraries(board_flasher_simulated PUBLIC board_flasher)
foreach(_target board_flasher board_flasher_simulated)
  set_target_properties(${_target} PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)
  # In Studio's own build the rules for its warnings and its coverage apply.
  if(COMMAND vss_set_warnings)
    vss_set_warnings(${_target})
  endif()
  if(COMMAND vss_enable_coverage)
    vss_enable_coverage(${_target})
  endif()
endforeach()
