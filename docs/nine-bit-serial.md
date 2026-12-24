# 9-bit serial and multi-drop addressing

Studio carries the ninth data bit of a program that sends it as mark or space parity. This page says how, and which
ports can do it. The last part lists what is not built.

## What 9-bit serial is

A character on a UART is a start bit, 5 to 8 data bits, an optional parity bit and one or more stop bits. In a 9-bit
scheme there are nine data bits, or eight data bits and a ninth bit that carries meaning instead of parity. On a bus
with one master and many slaves the ninth bit says what the other eight are:

* **Ninth bit set: an address.** Every receiver looks at it. A receiver whose address does not match ignores the bytes
  that follow.
* **Ninth bit clear: data.** Only the receiver that matched the last address keeps it.

This is where it is found:

| Where | How the ninth bit is used |
|---|---|
| MDB (the vending machine bus) | 9600 baud, 9 data bits. The master sets the ninth bit on the first byte of a message (the address and command). The slave sets it on the last byte of its answer |
| Intel 8051 style multiprocessor mode (and the many microcontrollers that copied it) | The ninth bit marks an address byte. A slave in address mode ignores bytes with the bit clear |
| Some RS-485 buses and PLC or building-control protocols | The same address-or-data idea. Which ones is a matter for the person who has the device, and Studio does not assume any |
| Modbus RTU | Not 9-bit. It uses 8 data bits and a silent gap of 3.5 characters. It is in the same family only because it is a multi-drop master and slave bus, and the gap is already a match in [response timing](response-timing.md) (`quiet_us`) |

The bit is not parity. Many UARTs that can do "9 bits" do it by using the parity bit position, and send it as mark or
space (always 1 or always 0) so that the value is the one the program chose.

## How Windows and real hardware handle it

The Windows serial API describes a port with `DCB.ByteSize` of 5 to 8, a parity of none, odd, even, mark or space, and
stop bits. There is no 9. A program that needs a ninth bit does one of these:

1. **Mark and space parity, changed byte by byte.** Set mark parity (the ninth bit is 1) and write the address byte.
   Wait for the transmitter to empty. Set space parity (the ninth bit is 0) and write the data. The program has to wait
   each time, because the parity setting applies to what is in the UART when it changes. Receiving works the other way:
   the program sets the parity it expects for data, and a byte whose ninth bit is the other value arrives as a parity
   error. The program learns it was an address from the error flag, `fErrorChar`, or `EV_ERR`. How well the error
   arrives in step with the data depends on the driver and the chip.
2. **A USB UART or adapter with a 9-bit mode and its own driver.** Some chips and multi-port boards have one, with a
   control call that sets the ninth bit for a write or reports it with each received byte. This is the vendor's own
   API and nothing in the standard serial interface carries it. It is not checked here which parts have it.

On POSIX the equivalent is `CMSPAR` (stick parity) with `PARMRK`, changed in the same way. A Linux pseudo terminal keeps
no parity at all: its slave is 8N1 whatever the program asks (`line_format::framing_known` records this), so a POSIX
virtual port cannot carry a ninth bit by that route.

## How Studio carries it

A program that sends a ninth bit changes the parity between two writes. So the bit is the same for every byte of one
write, and one value for each chunk is exact. A chunk has a `ninth_bit` (`libs/vss_core/include/vss/core/ninth_bit.hpp`):

| Value | Meaning |
|---|---|
| `set` | The bytes went out with mark parity. On an address bus they are addresses |
| `clear` | The bytes went out with space parity |
| `unknown` | The sender has no, odd or even parity, or its port cannot tell |

There is no port setting for it. A program that never sets mark or space parity gets `unknown`, and its traffic is what
it was before. The cost for that traffic is one small value copied with each chunk, with no allocation.

* **Links, delay lines and monitors** pass the value on with the bytes. Two chunks with a different value never become
  one.
* **A half-duplex bus** passes it on too. Its time on the wire was right already, because the bus counts the parity bit
  of the sender's format. A collision with `garble` inverts the bytes and the ninth bit, as on a wire.
* **Events and the traffic log** have it in `endpoint_event::ninth` and `traffic_record::ninth`.
* **Captures** in JSON Lines have `"ninth_bit": 0` or `1` on a data record where the value is known. `vss_cli play`
  sends it again. The `.cap` and `.csv` formats have no place for it.

A port that cannot carry the bit gets the bytes without it. The first time that the bit changes, the port's log says
so. A sender that keeps one parity for all its bytes is not an address bus, so it gets no message.

## Which ports can do it

| | From the program or device to Studio | From Studio to the program or device |
|---|---|---|
| Windows virtual port | Yes, from driver version 6 | Yes, as a parity error (see below) |
| POSIX virtual port | No. A pseudo terminal keeps no parity | No |
| Real serial port | No (see [What is not built](#what-is-not-built)) | No |
| RFC 2217, TCP and UDP | No. The protocols carry bytes only | No |
| Loopback and test devices | Yes | Yes |

### The Windows driver

* **From the program.** The driver keeps a mark for each `WriteFile`. From version 6 the mark also has the parity that
  was set when the program called. Studio splits what it reads at the marks, so each chunk has the bit of its own
  write. See [Break and write marks](windows-com-driver.md#break-and-write-marks).
* **To the program.** The program sets the parity it expects, which is space while it waits for data. For a byte with
  the other ninth bit, Studio sends the byte as a parity error, in order with the bytes around it. The program sees
  what a real UART gives it: the byte, `CE_RXPARITY` and `EV_ERR`. This costs one request for each such byte.
* **The parity is read when Studio sends.** A program that changes its parity must do so before the bytes arrive. A real
  UART has the same rule.
* **The driver keeps 256 write marks.** If Studio does not read them in time, the oldest are lost. Their bytes then
  have the bit of the write before them. The port's log says how many were lost.

## Why it is one value for each chunk

These are the other ways, and why they were not chosen:

* **A list of positions in the chunk, or a mask with one bit for each byte.** They are needed only if one chunk can hold
  both values. No sender makes such a chunk, because the parity applies to a whole write.
* **A 16-bit symbol for each byte.** It doubles every copy for a feature that few people use.
* **`data_bits` of 9 as a port setting.** The Windows serial API has no such value, so no program can ask for it. The
  parity already says what Studio needs.
* **A decoder that watches the port's parity.** The parity in the port's state is not tied to a write, so the decoder
  can only guess by time.
* **A separate type of port.** Such a port cannot be on an ordinary link, bus or monitor.

## What is not built

* **Real serial ports.** Studio could change between mark and space parity itself, and wait for the transmitter to be
  empty before each change. That is slow. Reading needs the parity errors in order with the bytes, which the serial
  library does not give.
* **Rules.** A response rule cannot match on the ninth bit.
* **Plugins.** The plugin protocol does not send the ninth bit to a decoder. An address-aware decoder, an address
  filter and a ready-made MDB device belong in a Pro plugin, and they need that field first.
* **A private format between two Studios** that carries the bit over a network port.
