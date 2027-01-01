# ESP32 proof

Throwaway. Never merge this branch. It answers two questions for the ESP32 plugin: does Espressif's
`esp-serial-flasher` work on Windows, and can Studio's serial transport carry a flash job?

Build with `-DVSS_ESP32_PROOF=ON`, target `esp32_proof`. The workflow `ESP32 proof` builds it for Windows.

Try a board in this order. Close every other program that uses its port first, Studio included.

    esp32_proof list
    esp32_proof COM5 info
    esp32_proof COM5 backup board.bin
    esp32_proof COM5 write 0x0 board.bin --mac aa:bb:cc:dd:ee:ff

`info` and `backup` only read, but they restart the board. `write` overwrites the flash of the board with that MAC address and refuses any other. It never writes eFuses. Use a board that may be
erased. Writing the backup back at 0x0 must leave the board working as before. A backup can hold Wi-Fi passwords and
keys: delete it after the test.

Tested so far: Espressif's QEMU, ESP32 in download mode, with `--no-stub --baud 115200`. Identify, read and write with
MD5 check match byte for byte. The simulator cannot run the stub or change speed (esptool fails there too), and it has
no reset lines, so those need a real board.
