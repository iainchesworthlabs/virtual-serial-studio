#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A BK7231N or BK7231T in download mode on a pseudo terminal, for beken_proof.

fake_chip.py N|T FLASH_FILE   prints the terminal's path, then serves it.
It ignores everything for the first 2 seconds, like a chip without power, and
damages one block answer, so that the repeat is tried too.
"""
import os
import struct
import sys
import time
import tty
import zlib

kind, path = sys.argv[1], sys.argv[2]
with open(path, "rb") as file:
    flash = file.read()
rom = kind == "N"
master, slave = os.openpty()
tty.setraw(master)
tty.setraw(slave)
print(os.ttyname(slave), flush=True)
started = time.monotonic()
damaged = False


def reply(code, data, is_long):
    if is_long:
        head = b"\x04\x0e\xff\x01\xe0\xfc\xf4" + struct.pack("<H", len(data) + 1)
    else:
        head = b"\x04\x0e" + bytes([len(data) + 4]) + b"\x01\xe0\xfc"
    out = head + bytes([code]) + data
    while out:
        out = out[os.write(master, out):]


def area(start, size):
    return bytes(flash[(start + i) % len(flash)] for i in range(size))


pending = b""
while True:
    pending += os.read(master, 4096)
    if time.monotonic() - started < 2:
        pending = b""
        continue
    while (at := pending.find(b"\x01\xe0\xfc")) >= 0:
        rest = pending[at + 3:]
        is_long = rest[:2] == b"\xff\xf4"
        if len(rest) < (4 if is_long else 1):
            break
        size = struct.unpack("<H", rest[2:4])[0] if is_long else rest[0]
        body = rest[4 if is_long else 1:]
        if len(body) < size:
            break
        code, data, pending = body[0], body[1:size], body[size:]
        if (code, is_long) == (0x00, False):
            reply(0x01, b"\0", False)
        elif (code, is_long) == (0x10, False):
            start, end = struct.unpack("<II", data)
            value = zlib.crc32(area(start, end - start + rom)) ^ 0xFFFFFFFF
            reply(0x10, struct.pack("<I", value), False)
        elif (code, is_long) == (0x0F, False):
            reply(0x0F, data, False)
        elif (code, is_long) == (0x09, True):
            start = struct.unpack("<I", data)[0]
            block = bytearray(area(start, 4096))
            if not rom and start < 0x11000:
                print("read of the protected bootloader", flush=True)
                block = bytearray(4096)
            if start % len(flash) == 0x20000 and not damaged:
                damaged = True
                block[7] ^= 1
            reply(0x09, b"\0" + data + block, True)
        elif (code, is_long) == (0x03, False) and rom:
            reply(0x03, data + struct.pack("<I", 0x7231C), False)
        elif (code, is_long) == (0x0E, True) and rom:
            reply(0x0E, b"\0\0\x85\x42\x15", True)
        elif (code, is_long) == (0x0E, False):
            print("reboot", flush=True)
        else:
            print(f"unexpected command {code:02x} long={is_long}", flush=True)
