# Beken proof

Throwaway. Never merge this branch. It answers one question for the board plugin: can Studio's serial transport
identify and back up a Beken BK7231N or BK7231T? It has no erase and no write command.

Build with `-DVSS_ESP32_PROOF=ON`, target `beken_proof`. The workflow `ESP32 proof` builds it for Windows.

Close every other program that uses the port first. Power the module from a proper 3.3 V supply, with its ground
joined to the adapter's ground. Connect the adapter to RX1 and TX1 (P10 and P11).

    beken_proof list
    beken_proof COM5 info
    beken_proof COM5 backup module.bin

When it asks, cut the module's power for a moment. With RTS wired to CEN, `--reset` does that instead. A backup can hold
Wi-Fi passwords and keys: keep it on that computer and delete it after the test.

`fake_chip.py` stands in for a chip on Linux. Against it, both chip types back up byte for byte and a damaged block is
read again. It was written from the same reading of the protocol, so only a real chip can confirm that reading.
Recognising a known bootloader is not tested.

The protocol was learned from [bk7231tools](https://github.com/tuya-cloudcutter/bk7231tools) (MIT).
