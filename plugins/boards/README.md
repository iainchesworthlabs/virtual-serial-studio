# Boards

A plugin for Virtual Serial Studio that identifies, backs up and flashes boards with an ESP32, an ESP8266, a Beken
BK7231N or a Beken BK7231T. It needs a Studio with plugin API 1.5.

## Install

A build with `VSS_BUILD_PLUGINS` puts the plugin in `plugins/com.iainchesworthlabs.boards` of the build folder.

```
vss_cli plugin install <that folder> --allow-unsigned
```

Then choose **Check again** on the Plugins page of Studio and allow the plugin to run. The command line cannot use a
board itself, so it says that the plugin may not run there. Studio can run it.

## Use

1. Choose the device in the list, and the kind of chip.
2. Press **Identify**. The chip restarts. Nothing is written.
3. Press **Back up** before you write anything. A backup holds everything in the board, and that can be the password of
   your Wi-Fi.
4. Choose a program. The panel says what the file is and fills in the address when it can tell. A file for another chip
   can't be written. Press **Write**. The plugin writes only to the board it identified, and reads back a checksum of
   what it wrote.

If the chip doesn't answer, the panel says what to check. **Test the adapter** finds out whether the fault is in the
adapter: take its wires off the board, join its TX and RX, and everything that it sends should come back.

**Read the log** shows what the board prints, and goes on after the board is written.

| Board | How it restarts | Address |
|---|---|---|
| ESP32 with a USB adapter chip | By itself, through DTR and RTS | A whole image at `0x0`, a program alone usually at `0x10000` |
| ESP32 with USB in the chip | By itself | The same |
| ESP32 on a bare adapter | By hand: hold BOOT, press and release RESET | The same |
| BK7231N, BK7231T | By hand: take the power off and give it back. Or choose DTR and RTS when RTS is wired to CEN | `0x11000` for a program. A UF2 file from ESPHome or LibreTiny says it itself |

A Beken module needs 3.3 V from a supply that can give a few hundred milliamps. The 3.3 V pin of many USB adapters can't. Connect TX
of the adapter to RX1 (P10), RX to TX1 (P11), and the grounds of the supply, the adapter and the module. Cut the power of
the module only, not of the adapter. The log of its program is often on TX2 (P0), which needs another wire.

The plugin never writes the first 0x11000 bytes of a BK7231T. They hold its start-up program, and the chip can't be
flashed over its serial port without it.

## Code

`host_link` sends requests to Studio and waits for answers. `device_port` is a device session as the port that
[`sdk/board-flasher`](../../sdk/board-flasher/README.md) wants. `boards_plugin` is the panel and its jobs.
`tests/system/test_system_boards_plugin.cpp` runs all of it against simulated chips.
