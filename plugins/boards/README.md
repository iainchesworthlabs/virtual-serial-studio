# Boards

This plugin for Virtual Serial Studio identifies, backs up and writes boards. It supports the ESP32 family, the ESP8266,
the Beken BK7231N and the Beken BK7231T. It must have a Studio with plugin API 1.5.

## Install

The plugin comes with Studio. Open the Plugins page of Studio and switch it on. On Windows, the installer lets you
select it.

To try a build of your own, install its folder. A build with `VSS_BUILD_PLUGINS` puts the plugin in
`plugins/com.iainchesworthlabs.boards` of the build folder.

```
vss_cli plugin install <that folder> --allow-unsigned
```

Then open the Plugins page of Studio, select **Check again** and permit the plugin to operate. The command line cannot use
a board. Thus, it tells you that the plugin cannot operate there. Studio can operate the plugin.

## Jobs

### Find the type of a board

1. Select the device in the list. If there is only one device, the panel selects it.
2. Click **Identify**. The plugin finds the type of chip automatically. It resets the chip, but it does not change the flash memory.
3. If the panel shows a procedure to start the chip manually, do that procedure.

If the chip does not respond, the panel shows what to examine. Click **Test the adapter** to find if the adapter is defective.

### Write a program

1. Identify the board.
2. Click **Make backup**. A backup contains all the data of the board. This can include your Wi-Fi password.
3. Select the program. The panel shows the type of the file, and sets the address if the file shows it.
4. Click **Write**. The plugin makes sure that the board is the one that you identified. After the write, it compares the checksums.
5. To see the output of the program, set **Read the log** to on.

The plugin does not write a file that is for a different type of chip.

### Go back to the previous program

1. Identify the board.
2. Click **Restore** and select the backup.

### Copy one board to a different board

1. Identify the first board and make a backup.
2. Connect the second board and identify it. Its flash memory must have the same size.
3. Click **Restore** and select the backup of the first board.

### Use a board that a port of Studio uses

Set **Stop the port that uses the board** to on. Studio stops the port during the job. Then it starts the port again.

## How each board starts

| Board | How it resets | Address |
|---|---|---|
| ESP32 with a USB adapter chip | Automatically, through DTR and RTS | `0x0` for a full image, usually `0x10000` for a program |
| ESP32 with USB in the chip | Automatically | The same |
| ESP32 on an adapter without DTR and RTS | Manually: hold BOOT, push and release RESET | The same |
| BK7231N, BK7231T | Manually: disconnect and connect the power. Automatically, if RTS connects to CEN | `0x11000` for a program. A UF2 file from ESPHome or LibreTiny contains its address |

If you start a Beken chip manually, it stays in its start-up program after you identify, back up or erase it. Thus, the
next job does not make a second start necessary. Click **Start program** to start its own program.

A Beken module must have a 3.3 V supply that can give 500 mA. The 3.3 V pin of many USB adapters cannot give that current.
Connect TX of the adapter to RX1 (P10) and RX of the adapter to TX1 (P11). Connect the grounds of the supply, the adapter
and the module. Disconnect only the power of the module, not the power of the adapter. Many Beken programs send their log on
TX2 (P0), which has a different pin.

The plugin does not write the first 0x11000 bytes of a BK7231T. They contain its start-up program. Without that program, you
cannot write the chip through its serial port.

## Code

`host_link` sends requests to Studio and waits for the results. `device_port` is a device session as the port that
[`sdk/board-flasher`](../../sdk/board-flasher/README.md) uses. `boards_plugin` is the panel and its jobs.
`tests/system/test_system_boards_plugin.cpp` tests all of it with simulated chips. `tools/ci/test_plugin_text.py` tests the
text against the rules of [`docs/writing-style.md`](../../docs/writing-style.md).
