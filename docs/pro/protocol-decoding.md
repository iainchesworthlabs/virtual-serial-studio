---
template: marketing.html
title: Protocol decoding and triggers
title_tag: "Protocol decoding and triggers, a Pro plugin: Virtual Serial Studio"
description: "Read a serial bus as frames. Decode Modbus, NMEA 0183, MIDI, LIN, DMX512 and your own protocol, and find the frame that does not fit. A Pro plugin for Virtual Serial Studio."
---
<!-- OWNER DECISION: the facts on this page come from plugins/protocol-decoding/README.md and plugin.json of the Pro repository (plugin com.virtualserialstudio.protocol 1.0.0, in the Pro release 1.0.0-beta.9). The limits in "What it does not do yet" are the ones that README states. The AquaLink, MIDI, LIN and DMX512 decoders are not checked against equipment, and the page says so. The Modbus RTU and Modbus ASCII decoders start in Studio v1.0.0-beta.9: the release acceptance run started both with their default settings. -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-crumb"><a href="../">Pro</a> / Protocol decoding and triggers</p>
<h1>Protocol decoding and triggers</h1>
<p class="icl-lead">Read a serial bus as frames, not as bytes. The plugin finds the frame that does not fit the protocol, and says why. It only reads, so it never changes or delays your data.</p>
<p><span class="vss-chip vss-chip--ok">In Pro 1.0.0-beta.9</span> <span class="vss-chip">Pro and Enterprise</span></p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a class="icl-button icl-button--ghost" href="../../pricing/">See pricing</a></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-row">
<div>
<h2>From bytes to frames</h2>
<p>In Community, the Monitor shows each transfer as text or hex. You find the fault by eye. A Modbus reply that fails its CRC looks like every other reply.</p>
<p>With this plugin, the Monitor has a <strong>Decoded</strong> view. Each row is a frame, with its name and its values. A frame that does not fit the protocol is marked, with the reason.</p>
<ol>
<li>Switch the plugin on in <strong>Tools, Plugins...</strong> The question lists what it asks to do.</li>
<li>In the Advanced view, open the menu of a port or a link. Choose <strong>Decode as...</strong></li>
<li>Pick the protocol, and change its settings if you need to. Choose <strong>Decode as</strong> and the name of the protocol.</li>
<li>Read the <strong>Decoded</strong> view of the Monitor.</li>
</ol>
<p><strong>Tools, Decoded traffic...</strong> lists the frames and the problems, newest first. <strong>Triggers only</strong> hides the frames. The Inspector of a port has a <strong>Decoding</strong> section. It says which decoder reads the port, with <strong>Settings...</strong>, <strong>Change...</strong> and <strong>Stop decoding</strong>.</p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-decoded-monitor-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-decoded-monitor-light.png" width="1280" height="800" alt="The Studio window in Advanced mode. The canvas joins the fixtures master and meter. The Inspector of master names the decoder Protocol from a description. The Monitor is set to Decoded. It lists a read request and its reply, an exception with code 2, and a write request. The last row is a frame with a wrong check value."></picture><figcaption>The decoder Protocol from a description, reading Modbus RTU frames. The last row is a reply with a wrong CRC.</figcaption></figure>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-intro">
<h2>Eight decoders</h2>
<p>Each decoder is a pure function of the bytes that it reads. The same bytes always give the same frames, however the port cuts them into reads.</p>
</div>
<div class="vss-table"><table>
<thead><tr><th scope="col">Decoder</th><th scope="col">Finds a frame by</th><th scope="col">Checks</th></tr></thead>
<tbody>
<tr><th scope="row">Modbus RTU</th><td>Length and CRC, silence, or both</td><td>The CRC-16, the function and its lengths, the quantities and values, the address and the exception codes. Each reply against its request, and the time to reply.</td></tr>
<tr><th scope="row">Modbus ASCII</th><td>The colon to the line end</td><td>The LRC, the hex digits and the same function checks. Each reply against its request, and the time to reply.</td></tr>
<tr><th scope="row">NMEA 0183</th><td>A <code>$</code> or <code>!</code> to the line end</td><td>The check value, the characters and the length. It names the fields of GGA, RMC, GLL, VTG, ZDA and HDT.</td></tr>
<tr><th scope="row">Your protocol</th><td>Start and end markers, an end marker, or silence</td><td>What your description file says. This includes the check value, the header, the message types, the field values and ranges, a counter and a reply to a request.</td></tr>
<tr><th scope="row">Jandy AquaLink</th><td><code>10 02</code> to <code>10 03</code>, with <code>10 00</code> stuffing</td><td>The checksum, the stuffing and the length. It names the commands and the device at the destination address.</td></tr>
<tr><th scope="row">MIDI</th><td>The status byte, its data bytes and running status</td><td>A data byte with no status, a message cut short, a system exclusive message with no end, and an undefined status byte.</td></tr>
<tr><th scope="row">LIN</th><td>A break, the sync byte, the protected ID, the data and the checksum</td><td>The sync byte, the parity of the ID, the classic or enhanced checksum, a header with no response, and a frame cut short.</td></tr>
<tr><th scope="row">DMX512</th><td>A break, the start code and up to 512 slots</td><td>The length of the break, packets that are too close together, more than 512 slots, and an unknown start code.</td></tr>
</tbody></table></div>
<p>Not checked against equipment yet: AquaLink against a controller, and MIDI, LIN and DMX512 against a device. The AquaLink decoder follows public descriptions of the bus.</p>
<p><strong>In Pro 1.0.0:</strong> DMX512 and MIDI move to the plugin Stage and lighting. NMEA 0183 moves to Navigation and drones, and LIN moves to Vehicle buses. <a href="../more-plugins/#what-moves">What moves</a>.</p>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-row">
<div>
<h2>Every problem becomes a trigger</h2>
<p>A trigger records the time of the bytes and the port. It records where the frame starts, how long it is, and the field. It records the value that it expected and the value that it found. For a reply that never came, the time is the end of the request plus the time allowed.</p>
<div class="vss-table"><table>
<thead><tr><th scope="col">Kind</th><th scope="col">What it means</th></tr></thead>
<tbody>
<tr><th scope="row">Framing</th><td>A frame starts and does not end, runs over its longest length, or has stray bytes between frames.</td></tr>
<tr><th scope="row">Unknown type</th><td>A frame has a message type that the protocol does not list.</td></tr>
<tr><th scope="row">Unknown value</th><td>A field has a value outside its list or its range.</td></tr>
<tr><th scope="row">Check</th><td>The CRC, LRC or checksum is wrong.</td></tr>
<tr><th scope="row">Length</th><td>The length field does not match the bytes that arrived.</td></tr>
<tr><th scope="row">Timeout</th><td>A request got no reply in the time allowed.</td></tr>
<tr><th scope="row">Sequence</th><td>A reply has no request, a second request comes before a reply, or a counter skips or repeats.</td></tr>
<tr><th scope="row">Contention</th><td>Studio reports that two ports sent at once, or too soon, on a shared bus. The plugin adds the frames that were on the wire.</td></tr>
<tr><th scope="row">Line error</th><td>The port reported an error, such as a parity error, a framing error or an overrun.</td></tr>
<tr><th scope="row">Decoder lost</th><td>Studio dropped bytes before the decoder. The decoder forgets its frame and starts again at the next frame start.</td></tr>
</tbody></table></div>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-plugin-found-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-plugin-found-light.png" width="1280" height="800" alt="The Plugins window with Protocol decoding and triggers selected. Under What it runs, the decoder Protocol from a description has the state Running. Under What it found, a table has the columns Time, Place, Direction, What and Kind. The newest rows are a Timeout and a frame with a wrong check value. They are followed by a Check problem, where the value 0B0B was found and 0A0A was expected. The next rows are a read holding registers request and a second Timeout."></picture><figcaption>What it found, in Tools, Plugins... Each row is a frame or a problem. The column Kind says which.</figcaption></figure>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>Keep the traffic around a fault</h2>
<p>A rules file says what happens next. A rule picks the triggers by their kind, their port and their direction. It can also pick a decoded frame by one of its fields.</p>
<p>The action <code>keep</code> asks Studio to keep the traffic around the trigger. In the example, it keeps 2 seconds before the trigger and 1 second after it.</p>
<pre class="vss-code"><code>{
  "trigger_format": 1,
  "rules": [
    { "name": "keep the traffic around a bad check value",
      "when": { "kinds": ["check", "framing"],
                "places": ["bus-1"], "direction": "rx" },
      "then": [ { "keep": { "before_s": 2, "after_s": 1 } } ] }
  ]
}</code></pre>
</div>
<div>
<h2>Decode a protocol of your own</h2>
<p>Write the protocol down in one JSON file. The file says how a frame starts and ends. It says how the check value is worked out, what the header and the messages hold, and which reply a request expects.</p>
<ul class="vss-ticks">
<li>Check values: CRC-16 Modbus, CRC-16 CCITT, an 8-bit sum, an 8-bit XOR, an LRC, or a CRC that you give by its parameters.</li>
<li>Fields: whole numbers from 8 to 64 bits, floats, BCD, text and bytes, each with a name, a list of values or a range.</li>
<li>A counter that must rise by a step, and a reply that must arrive in a time that you set.</li>
</ul>
<p>The reader is strict. An error names the place, for example <code>messages[2].fields[1].type: unknown type "u128"</code>.</p>
</div>
</div>
<h3>An example: five Modbus RTU messages in one file</h3>
<p>The plugin accepted this description. It decoded the frames in the first picture on this page. A frame ends after 1750 microseconds of silence. A reply must come within 500 milliseconds.</p>
<pre class="vss-code"><code>{
  "protocol_format": 1,
  "id": "com.example.modbus-rtu-subset",
  "name": "Modbus RTU, a subset",
  "byte_order": "big",
  "framing": { "gap_us": 1750, "max_length": 256 },
  "check": { "algorithm": "crc16_modbus", "covers": [0, -3], "at": -2, "byte_order": "little" },
  "header": [ { "name": "address", "type": "u8" }, { "name": "function", "type": "u8" } ],
  "type_field": "function",
  "messages": [
    { "name": "read holding registers request", "type": 3, "from": "controller",
      "fields": [ { "name": "start address", "type": "u16" },
                  { "name": "quantity", "type": "u16", "range": [1, 125], "strict": true } ],
      "reply": { "one_of": ["read holding registers reply", "read holding registers exception"],
                 "within_us": 500000, "same": ["address"] } },
    { "name": "read holding registers reply", "type": 3, "from": "device",
      "fields": [ { "name": "byte count", "type": "u8" },
                  { "name": "values", "type": "bytes", "length": "byte count" } ] },
    { "name": "read holding registers exception", "type": 131, "from": "device",
      "fields": [ { "name": "exception code", "type": "u8",
                    "values": { "1": "illegal function", "2": "illegal data address",
                                "3": "illegal data value", "4": "server device failure",
                                "5": "acknowledge", "6": "server device busy",
                                "8": "memory parity error", "10": "gateway path unavailable",
                                "11": "gateway target failed to respond" },
                    "strict": true } ] },
    { "name": "write single register request", "type": 6, "from": "controller",
      "fields": [ { "name": "register address", "type": "u16" },
                  { "name": "register value", "type": "u16" } ],
      "reply": { "one_of": ["write single register reply"], "within_us": 500000,
                 "same": ["address"] } },
    { "name": "write single register reply", "type": 6, "from": "device",
      "fields": [ { "name": "register address", "type": "u16" },
                  { "name": "register value", "type": "u16" } ] }
  ]
}</code></pre>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-text">
<h2>Modbus RTU on a real COM port</h2>
<p>A Modbus RTU frame ends after 3.5 character times of silence. A COM port hands over its bytes in pieces, so the silence is not reliable. The plugin can find frames by length and CRC instead.</p>
<p>Set <strong>Frames end at</strong> to <strong>Length, CRC and silence</strong>, <strong>Length and CRC only (ignore times)</strong> or <strong>Silence only</strong>. With length and CRC only, the same bytes give the same frames however the port cuts them.</p>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-row">
<div>
<h2>You stay in charge</h2>
<p>The plugin asks to read your ports and your licence file. It asks to read the data of the ports and links that you decode, and the rules file that you choose. The other permissions are optional.</p>
<p>Studio shows each permission with the reason that the plugin gives, and puts a warning on the ones that give a plugin the most. The plugin runs as a program of its own, and on Windows in a sandbox.</p>
<p>It checks its own licence. Without a valid licence it stays idle, and its status says why.</p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-plugins-list-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-plugins-list-light.png" width="1280" height="800" alt="The Plugins window with four plugins, all On. They are Advanced fixture, Diagnostics and replay, Protocol decoding and triggers, and Remote control and monitoring. Each row says Official. The detail of Protocol decoding and triggers says Signed by Virtual Serial Studio, with a badge. Under the permissions, each sentence has the reason that the plugin gave. The sentence about reading the data of ports and links has a warning mark."></picture><figcaption>Each official plugin shows Official, and says who signed it. Studio lists what the plugin asks to do.</figcaption></figure>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<h2>What it does not do yet</h2>
<ul class="vss-ticks">
<li>LIN and DMX512 need breaks. A virtual port, a fixture, a replay and an RFC 2217 server report them. A real serial port reports them too, but on Windows the driver of the adapter must support it. With no breaks, the decoders find no frame and say so once.</li>
<li>A protocol description frames by markers or by silence. Frames with a length field or a fixed length are <span class="vss-chip vss-chip--plan">Planned</span> for Pro 1.0.0. A LIN description file is not read. The plugin Vehicle buses reads one, and it is also <span class="vss-chip vss-chip--plan">Planned</span></li>
<li>A Modbus function code that is not in the plugin's table, such as 43, is reported as an unknown type. Its frame still ends at a valid CRC.</li>
<li>The AquaLink decoder does not know the layout of the data, or the reply timing, so it does not claim them.</li>
<li>A decoder that finds frames by silence reports the last frame of a burst when later traffic arrives.</li>
<li>The command <code>vss_cli protocol check</code> and the test corpus for a description are not built.</li>
</ul>
<ul class="vss-links"><li><a href="../../guide/plugins/#decoding-traffic">Decoding traffic in the guide</a></li><li><a href="../../products/plugins/">How plugins work</a></li><li><a href="../../pricing/">Pricing</a></li></ul>
</div></section>

<section class="icl-section icl-cta"><div class="icl-wrap">
<h2>Find the next bad frame faster</h2>
<p class="icl-lead">Pro costs $49.99 USD per seat, and you pay once. You get a year of support and new versions. A seat is two computers.</p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a href="../">What else Pro adds</a></div>
</div></section>
