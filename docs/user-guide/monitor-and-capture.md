# Monitor and capture

## Watching traffic

**Topology → Watch traffic** makes a read-only copy of a port. Choose the port
and a name for the watcher (the dialog suggests `<port>-monitor`) and press
**Start watching**. The watcher is a Studio-only port. The ports list shows it,
so you can remove it when you finish. It never drives modem lines, and it never
sends anything to the ports it watches.

To watch a [shared bus](connecting-ports.md), choose **Bus of <ports>** in
**Port to watch**. The bus has one entry after the ports. The watcher is named
`bus-monitor-1` and so on. You can also right-click the bus, or a port on the
bus, and choose **Add a monitor to the bus...**. On the canvas, the **Monitor**
tile has the same entry in its **Watched** list.

Studio makes the monitor from the first port on the bus. That port sees what its
own program sends, and what every other port on the bus sends to it. The watcher
therefore gets all of the traffic on the bus, once. The bus does not change, and
the watcher is not a member of it. If you take the first port off the bus, the
monitor stays with that port and shows only that port. Remove the watcher and
watch the bus again to follow what remains.

With **Open the monitor when it is ready** ticked, Studio selects the watched
port and brings the monitor to the front. The monitor does not filter to that
port. You can set the port filter yourself. At the Simple level,
**Show me the data going through** on a setup's page also shows the traffic. It
makes no watcher port.

<picture><source srcset="../../images/watch-traffic-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/watch-traffic-light.png" width="760" height="600" alt="The Watch traffic dialog with the port to watch and the watcher name. Open the monitor when it is ready is ticked."></picture>

## The monitor and the Send panel

The **Monitor** shows a row for each transfer. The columns are **Time**,
**Port**, **Direction** (`RX`, `TX` or `DROP`), **Bytes** and **Preview**. A
`DROP` row is one line each time a link's dropped count grows. This is for bytes
that a port without the owner's right to write tried to send. It shows the count
and not the bytes, because the hub does not publish them.

- **Pause** (or `Space` in the table) stops the view from adding rows. Traffic
  still flows and is counted.
- **Clear** empties the view.
- **Follow** keeps the newest row visible. If you scroll up, press `Page Up`,
  `Up` or `Home`, or select a row that is not the newest, Studio unticks
  **Follow**. The rows then stay where they are while new rows arrive. If you
  scroll back to the end, press `End` or `Ctrl+End`, or tick **Follow**, Studio
  turns **Follow** on again. **Pause**, **Resume** and **Clear** do not change
  **Follow**.
- A serial break is a row of its own. Its **Preview** reads **Break** and the
  length. If a device did not report the length, it reads **Break, at least**
  followed by the length. While the break is held, it reads **Break, running**.
  A break goes over the links, delays and buses that carry data. The Log shows it
  as a **Break** event. A capture file holds a break as a record of its own (see
  [Capture files](#capture-files)).
- To send a break, use **Break** in the **Send** panel of the Advanced view. Choose
  the port, then the length in microseconds, from 1 to 10,000,000. When the port
  cannot show a break, the button is off and its tooltip says why. On a real
  serial port, the length is accurate to about a millisecond.
- To resize a column, drag a divider. You can also use `Ctrl+Alt+Left` and
  `Ctrl+Alt+Right` with the cursor in the table. `Ctrl+Alt+0` fits a column to
  its heading and contents. Studio keeps the widths. **Open in monitor** on a
  port sets the port filter to that port and says so in the status bar.
- The preview switch shows payloads as **ASCII** or **Hex**. You can filter by
  port and by RX, TX or Dropped, search the payload (`Ctrl+F`), and save the
  visible rows with **Export > Export as text**. **Export > Export capture**
  saves the same rows as a capture file (see [Capture files](#capture-files)).
- **Gap** (Advanced) is the time since the row above it. It shows the pauses
  between messages, for example the silence that ends a Modbus frame. If you
  filter the rows, the gap is to the row above that is still shown.
- To mark a row (Advanced), select it and press `Ctrl+B`. `F3` goes to the next
  bookmark and `Shift+F3` to the previous one. These actions are also in the
  **Marks** menu and when you right-click a row. Studio does not save bookmarks,
  and a bookmark goes when its row leaves the history.
- To colour the rows that hold a text or some bytes (Advanced), choose **Marks >
  Highlight rules**. Add a rule, choose **Text** or **Hex**, type the pattern and
  pick a colour. If more than one rule matches a row, the first one colours it.
  Each row is matched on its own, so a pattern that is split over two rows is not
  found. Studio keeps the rules.
- While a plugin decoder runs, the Monitor has a **Decoded** view next to **ASCII**
  and **Hex**. To see which decoder reads a port, or to change or stop it, look at
  the **Decoding** section in the Inspector of that port. See [Decoding
  traffic](plugins.md#decoding-traffic).
- The monitor keeps the latest 100,000 rows, and no more than 32 MiB of their
  bytes. You can change both limits in **Settings**. It drops the oldest first.
  The **Preview** column stops at 256 bytes, but the rows keep every byte for
  **Export capture**. The decoded frames of the **Decoded** view are a second
  history with the same row limit. The raw reads that the **Decoded** view hides
  do not push frames out, and frames do not push raw rows out. The frames have
  no bytes of their own, and **Export capture** does not save them. For a record
  that is not limited by what the window holds, use `vss_cli capture`.

### Plotting numbers

At the Advanced level, **View → Panes → Plot** draws the numbers that a device
sends as text. Use it to watch a sensor or to tune a control loop. The pane opens
as a tab beside the Monitor. While it is closed, it reads no traffic.

Each line of text is one point in time. Studio reads these lines:

| Line | What it draws |
| --- | --- |
| `21.5` | One value, named **Value 1** |
| `21.5,40;3` or `21.5 40 3` | **Value 1**, **Value 2** and **Value 3** |
| `temp:21.5,humidity:40` | **temp** and **humidity** |
| `temp = 21.5 C, supply = 3.3 V` | **temp** and **supply** |
| `temp:21.5,status:ok` | **temp** only |

Commas, semicolons, tabs and spaces separate the values. The decimal sign is a
full stop. A line without names is drawn only when every part of it is a number,
so messages such as `Boot v1.2` do not reach the chart. Studio does not draw
binary data.

- **Automatic** draws the first port that sends numbers, and shows its name. To
  draw another port, choose it from the list. The chart then starts again.
- The time list sets how much of the past the chart shows, from 10 seconds to
  5 minutes. The right edge is the newest number.
- **Pause** holds the chart still. Studio records the numbers that arrive, and
  **Resume** shows them. **Clear** starts again.
- The table is the key of the chart. It has the latest, lowest and highest value
  of each line. To hide a line, clear its check box. The scale then fits the
  lines that remain.
- To read the values at one time, point at the chart. From the keyboard, move
  to the chart and press `Left` or `Right`. `Esc` removes the marker.

The chart draws the first eight values, with the newest 20,000 points of each. A
fast stream can send more than the window can read. Studio then leaves some
lines out of the chart. The ports are not affected.

## Capture files

A capture is the traffic, written with its exact time, in a form that another
program can read. The monitor's **Export as text** is for reading. Its **Time** is when
the window received a batch, and it cuts each payload to the preview.

**Export capture** and `vss_cli capture` write every byte. The time is the time
that the engine read when the bytes moved. That is a single clock for every port,
including a port whose other end is on another computer. The engine never uses
the clock of the remote machine.

Each record has an offset from the start of the capture, the port, a direction
and the bytes of one transfer. The direction is from the
port's point of view:

- **R** is bytes that the port *received*, from whatever is attached to it: the
  program that opened it, a device, a remote client.
- **W** is bytes *written to* the port, which the hub sent on to that attachment.

On a link, one transmission is `R` on the port of the sender. It is `W` on the
port of every receiver. A watcher port that you make with **Watch traffic** shows
it one time, as `W`. To keep one row for each message, capture only the port that
you want. On the command line, use `--port`. In the window, set the port filter
first, because the export writes the rows that pass the filters.

| Format | What it holds |
|---|---|
| `.cap` | Text: `[         142] R 0x10\|0x02\|0x50`, one line per transfer. The offset is right aligned in ten columns, the bytes are lower-case hexadecimal, and lines that start with `#` are comments. The file has no port names, so capture one port per file. A break is a comment line (see below). |
| `.csv` | A header row, then `time_utc,offset_ms,port,direction,bytes,hex,offset_ns,duration_ns` for each transfer. These are the absolute time, the offset, the port name, `R` or `W`, the length, the bytes as `10 02 50` and the offset in nanoseconds. The last column is the length of a break in nanoseconds. |
| `.jsonl` | One JSON object per line. The first has `started_utc`, the wall clock at offset zero, and `version`, which is 2. Each later one has `offset_ms`, `offset_ns`, `time_utc`, `port`, `direction`, `bytes` and `hex`. |

The offset in `.cap` is whole milliseconds, so two transfers in the same
millisecond have the same offset. `.csv` and `.jsonl` also have the offset in
nanoseconds. The order of the lines is the order in which the engine delivered
them.

**To read a capture again**, choose **File > Open capture** (Advanced) and pick a
`.cap` or a `.jsonl` file. It opens in a window of its own with the tools of the
Monitor: the filters, the search, **Gap**, **Marks** and **Export**. The running
setup is not touched, and you can open more than one file.

A `.cap` file has no
port names, so its port is **Unnamed port**. Studio also reads no start time from
it, and its times count from the start of the file. Studio does not read
`.csv` captures, and it does not open a file of more than 256 MB. To send the
bytes of a capture to a port, use `vss_cli play`.

**A break is a record of its own**, in the same file as the bytes around it. A
serial break has no bytes. It has a time and a length. The record is written
when the break ends, and its offset is the time the break began.

| Format | The record of a break |
|---|---|
| `.cap` | A comment line: `# break 12.345678901 R 88000 ns`. The numbers are the offset in seconds, the direction and the length. `at-least` after `ns` means that the length was not measured. `open` means that the break was still on when the capture stopped. Other programs that read `.cap` skip the line. |
| `.csv` | A row with direction `B`, no bytes, and `offset_ns` and `duration_ns` filled in. |
| `.jsonl` | `{"type":"break","offset_ms":...,"offset_ns":...,"port":...,"direction":"R","phase":"complete","duration_ns":...,"measured":true}`. The line has no `hex`. `"open":true` is added for a break that was still on at the end. A reader for version 1 skips the line and counts it. |

`R` is a break that the port received, from a device or a remote client. `W` is
a break that was sent out through the port. A device that reports a break does
not report its length. Studio then writes one character time at the rate of the
port, and `measured` is false. Read that length as "at least".

A break that started before the capture is not written. A break that is still on
when the capture stops is written with the length it had at that time.

**Send** writes bytes into an open port. The line above it says "Sending from"
the selected port. The list beside **Send** can change the port. **Pin** keeps
the port that **Send** uses when you select another port.

To send text, type it. To send hexadecimal, tick **Hex** and type the bytes.
Studio checks the hexadecimal as you type. The list beside it adds **CR LF**,
**LF** or **CR** after the bytes, or nothing. Press **Send**.

In the advanced view, the checksum list adds a checksum of the bytes, before the
line ending. It can be a one-byte sum, a one-byte XOR, or the CRC-16 of Modbus
with its low byte first. The panel then shows the bytes that it will send. For a Modbus RTU
request, also choose **No ending**.

**Send a file** (advanced view) sends the bytes of a file as they are, with no line
ending and no checksum. Studio gives the port the next piece when the last one is
out. While a file is on its way, you cannot send anything else from that
port. **Stop file** ends it, but the bytes that the port already has still go out.

In the advanced view, **Break** sends a serial break from the port. The box beside it
sets the length in microseconds, from 1 to 10,000,000. A fixture speaks the break as
if the device sent it. A real serial port holds its line low for that time, with an
accuracy of about 1 ms. A port that cannot show a break turns **Break** off, and the
tooltip says why. The Inspector shows the breaks that a port received and sent next
to its byte counts.

**Repeat** sends every 50 to 5000 ms until you press **Stop repeat**. **Saved
sends** keeps your favourites. Engine errors appear as a message and in the log.
At the Simple level, **Type to** on a setup's page does the same for its port.
