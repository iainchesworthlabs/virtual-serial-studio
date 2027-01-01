# SPDX-License-Identifier: GPL-3.0-or-later
#
# Throwaway proof, never to be merged: Espressif's esp-serial-flasher on top of
# Studio's own serial transport.  Configure the repository with
# -DVSS_ESP32_PROOF=ON and build the target esp32_proof.

include(FetchContent)
set(PORT USER_DEFINED)
FetchContent_Declare(esp_serial_flasher
  GIT_REPOSITORY https://github.com/espressif/esp-serial-flasher.git
  GIT_TAG 00a147df784c5556a89b6db6aa3c6f98dbe55961)
FetchContent_MakeAvailable(esp_serial_flasher)
# It uses _Static_assert, which MSVC takes only as C11.
set_target_properties(flasher PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

add_executable(esp32_proof main.cpp)
target_compile_features(esp32_proof PRIVATE cxx_std_23)
target_link_libraries(esp32_proof PRIVATE vss_ports flasher)

# The library packs its wire structures with a GCC attribute, which MSVC does
# not know.  Give these three files the same packing with a pragma.  Nothing in
# the public headers is packed, so main.cpp sees the same layouts.
if(MSVC)
  foreach(file private_include/protocol.h private_include/sip.h src/protocol_spi.c)
    set(path "${esp_serial_flasher_SOURCE_DIR}/${file}")
    file(READ "${path}" text)
    if(NOT text MATCHES "pragma pack")
      string(REGEX REPLACE "typedef (struct|enum) __attribute__\\(\\(packed\\)\\)"
        "#pragma pack(1)\ntypedef \\1" text "${text}")
      file(WRITE "${path}" "${text}\n#pragma pack()\n")
    endif()
  endforeach()
endif()
