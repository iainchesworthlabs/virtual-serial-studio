# SPDX-License-Identifier: GPL-3.0-or-later
#
# Throwaway proof, never to be merged: reads Beken BK7231N and BK7231T chips
# over Studio's own serial transport.  Configure with -DVSS_ESP32_PROOF=ON.

add_executable(beken_proof main.cpp)
target_compile_features(beken_proof PRIVATE cxx_std_23)
target_link_libraries(beken_proof PRIVATE vss_ports)
