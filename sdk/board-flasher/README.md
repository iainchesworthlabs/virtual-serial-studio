<!-- SPDX-License-Identifier: BSD-2-Clause -->

# Board flasher

A C++17 library that talks to the start-up program of a microcontroller over a serial port. It tells which chip it is, reads
the flash memory, writes it and starts the program in it.

| Family | Chips | How |
|---|---|---|
| `family::esp` | ESP32, S2, S3, C2, C3, C5, C6, C61, H2, H21, H4, P4, S31, and ESP8266 at 115200 baud only | Espressif's [esp-serial-flasher](https://github.com/espressif/esp-serial-flasher) |
| `family::beken` | BK7231N, BK7231T | Written here, after [bk7231tools](https://github.com/notkmhn/bk7231tools) |

## Licence

This folder is under the BSD 2-Clause licence ([LICENSE](LICENSE)), not under the GPL like the rest of the repository, so
another program may copy it. It includes nothing from the rest of the repository. esp-serial-flasher is under the Apache
licence 2.0, and the helper programs in it under the Apache licence 2.0 or the MIT licence. CMake fetches it; to build
without a network, set `BOARD_FLASHER_ESP_DIR` to a copy of the commit that `CMakeLists.txt` names.

## Use

The library opens no port. Derive a class from `board_flasher::port`, and:

```cpp
#include <board_flasher.hpp>

using namespace board_flasher;

connect_options options;
options.kind = family::esp;
options.reset = reset_kind::lines;

const auto board = board::connect(port, options);
board->set_speed(921600);
const auto backup = board->read(0, board->info().flash_size);
board->write(0x10000, program);
board->restart(115200);
```

Everything throws `flash_error` when the chip does not do it. An exception of the caller's own port passes through, which is
how to stop.

## What it does not do

- It never writes eFuses. The sources of esp-serial-flasher that can are not built.
- It does not write a chip with flash encryption, secure boot or secure download mode. `board_info::secured` tells.
- It does not write the first 68 KB of a BK7231T, which hold its start-up program. Without that, the chip can't be reached
  over its serial port again. It writes the whole flash memory of a BK7231N, whose start-up program is in its ROM.

## Look at a file first

`program_file.hpp` says what a file is, which chip it is for and where it goes:

```cpp
const file_facts file = look_at_file(bytes, bytes.size(), "firmware.bin");
if (const std::string wrong = why_not(file, board->info()); !wrong.empty())
    return wrong; // "This file is for the ESP32-S3, and the board has the ESP32-C6."
```

A UF2 file of LibreTiny or ESPHome for a BK7231 (`file_kind::uf2`) holds its own addresses. `unpack_uf2` gives its parts,
each for one `board->write`.

Files for the ESP32 family name their chip. A BK7231N and a BK7231T don't run each other's programs, and only the name of a
file can tell them apart. `chip_is_sure` is false then, and `why_not` lets the file through.

## Testing without a board

The target `board_flasher_simulated` has `simulated_chip`, which answers as the real chips do as far as this library uses
them, and `simulated_port`, which connects one to the library. `simulated_faults` makes it misbehave. It doesn't show what a
real board does about time, wires and power, so test on a board too.
