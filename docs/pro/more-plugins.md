---
template: marketing.html
title: Nine more plugins
title_tag: "Nine more Pro plugins, for any protocol or one field: Virtual Serial Studio"
description: "Nine Pro plugins for Virtual Serial Studio: lighting, unknown protocols, navigation, bus health, golden runs, embedded links, meters, vehicles, and door readers with cash devices."
---
<!-- OWNER DECISION: the owner put all nine plugins in the scope of Pro 1.0.0 on 2026-12-24. The facts on this page come from the README and plugin.json of each plugin at the tag v1.0.0-rc.8 of the Pro repository. The Pro release candidates have them from 1.0.0-rc.3. When Pro 1.0.0 is published, change the chips. None of the plugins has run with real equipment, and the page says so. -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-crumb"><a href="../">Pro</a> / Nine more plugins</p>
<h1>Nine more plugins</h1>
<p class="icl-lead">Six plugins read the protocols of one field of work, such as lighting, meters or vehicles. Three plugins help with any protocol: they work it out, measure the bus, or compare two runs.</p>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span> <span class="vss-chip">Pro and Enterprise</span></p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a class="icl-button icl-button--ghost" href="../../pricing/">See pricing</a></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2>What to know first</h2>
<p>These plugins are in the Pro 1.0.0 release candidate, for Windows and Linux. Their automatic tests pass on both. They are not checked against real equipment yet.</p>
<p>All of them only read. They never change or delay your data. Each of them has a panel.</p>
<p>The six plugins for one field of work add protocols to <strong>Decode as...</strong> on a port, as <a href="../protocol-decoding/">Protocol decoding and triggers</a> does. You switch the other three on or off for a port, in their panel or under <strong>Analyse</strong> in the menu of the port.</p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-decode-as-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-decode-as-light.png" width="960" height="680" alt="The window Decode meter. On the left are the families, with the number of protocols in each. There are 31 protocols in total. In the middle is the list of protocols with a search box. On the right are the settings of the protocol that is chosen."></picture><figcaption>Decode as... with all the plugins on. Each plugin with decoders is a family on the left.</figcaption></figure>
<div class="vss-table"><table>
<thead><tr><th scope="col">Plugin</th><th scope="col">Use it for</th></tr></thead>
<tbody>
<tr><th scope="row"><a href="#stage-and-lighting">Stage and lighting</a></th><td>DMX512 with RDM, ENTTEC DMX USB Pro, MIDI</td></tr>
<tr><th scope="row"><a href="#protocol-detective">Protocol detective</a></th><td>A protocol that you do not know</td></tr>
<tr><th scope="row"><a href="#navigation-and-drones">Navigation and drones</a></th><td>NMEA 0183, AIS, UBX, RTCM 3, MAVLink, CRSF, SBUS</td></tr>
<tr><th scope="row"><a href="#bus-health">Bus health</a></th><td>The device that slows or damages a bus</td></tr>
<tr><th scope="row"><a href="#golden-run">Golden run</a></th><td>A run that must match a good run</td></tr>
<tr><th scope="row"><a href="#embedded-links">Embedded links</a></th><td>Modems, PPP, SLIP, COBS, Bluetooth HCI, ESP bootloader, XMODEM</td></tr>
<tr><th scope="row"><a href="#buildings-and-metering">Buildings and metering</a></th><td>BACnet MS/TP, M-Bus, IEC 62056-21, P1, DLMS/COSEM, SML, VE.Direct</td></tr>
<tr><th scope="row"><a href="#vehicle-buses">Vehicle buses</a></th><td>LIN, SLCAN, ELM327, K-line</td></tr>
<tr><th scope="row"><a href="#access-and-payment">Access and payment</a></th><td>OSDP, ccTalk, SSP, PN532</td></tr>
</tbody></table></div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-intro">
<h2 id="for-any-protocol">For any protocol</h2>
</div>
<h3 id="protocol-detective">Protocol detective</h3>
<p>Switch it on for a port, and its panel proposes how the unknown protocol works. It looks for the start and the end of a frame, the check value, and the job of each byte. It can work out the polynomial of a CRC from the frames.</p>
<p>You can save the result as a draft protocol description. Protocol decoding and triggers then decodes the port with it.</p>
<p>The plugin proposes, and it does not know. It does not find escape bytes or a check value that is sent as text.</p>
<h3 id="bus-health">Bus health</h3>
<p>It measures a bus on which one master asks devices in turn. The panel has one row for each device. A row shows requests, answers, missed and damaged replies, retries, reply times and the share of the time.</p>
<p>The part <strong>What stands out</strong> says it in words, for example that one device never answered. You can save the table as CSV.</p>
<p>It reads Modbus RTU, Modbus ASCII, Jandy AquaLink and other protocols with an address at a fixed byte. On a real COM port the times are good to milliseconds only.</p>
<h3 id="golden-run">Golden run</h3>
<p>Save the traffic of a good run. The plugin compares later runs with it, frame by frame and field by field. The result is a pass or a fail with the differences, in the panel and as JUnit XML.</p>
<p>It ignores clocks, counters and checksums from the start, and says why for each field. You can ignore more fields or permit a tolerance for a number.</p>
<p>It has its own copy of almost all the decoders on this page. You do not install the other plugins for it. Frames that come in a different order in each run are differences.</p>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2 id="for-one-field-of-work">For one field of work</h2>
</div>
<h3 id="stage-and-lighting">Stage and lighting</h3>
<p>It reads DMX512 with RDM, the messages of an ENTTEC DMX USB Pro, and MIDI. MIDI includes show control, time code and machine control.</p>
<p>The panel <strong>DMX512 channels</strong> shows the level of every channel. It lists the RDM devices that answered, and the devices whose channels overlap.</p>
<p>DMX512 needs a port that reports breaks. On Windows, a Prolific PL2303 adapter does, and a CH343 adapter does not. An ENTTEC DMX USB Pro does not need this, because it sends messages of its own.</p>
<h3 id="navigation-and-drones">Navigation and drones</h3>
<p>For receivers, it reads NMEA 0183, u-blox UBX and RTCM 3, also when they are mixed on one line. For ships, it reads AIS. For drones and remote controls, it reads MAVLink 1 and 2, CRSF and SBUS.</p>
<p>The panel shows the position, the satellites, the battery, the link quality and the lost packets, as far as the line has them. A MAVLink definition file adds messages.</p>
<p>A receiver that stops keeps its last position in the panel. SBUS has no check value, so the plugin cannot see a damaged channel.</p>
<h3 id="embedded-links">Embedded links</h3>
<p>It reads a link layer by layer. For a modem, it reads the AT commands, then the CMUX channels or the PPP link, and then the IP packets in them.</p>
<p>It also reads SLIP, COBS and HDLC frames with CBOR, MessagePack or Protocol Buffers in them. Other decoders read Bluetooth HCI (H4), the ESP bootloader, XMODEM and YMODEM. The panel can save the files that a transfer sent.</p>
<p>It does not read ZMODEM, the three-wire Bluetooth transport (H5) or the advanced option of CMUX.</p>
<h3 id="buildings-and-metering">Buildings and metering</h3>
<p>It reads BACnet MS/TP, wired M-Bus, IEC 62056-21, the P1 port, DLMS/COSEM in HDLC frames, SML and VE.Direct.</p>
<p>The panel <strong>Meter readings</strong> shows each reading with its unit. The panel <strong>MS/TP ring</strong> shows who passes the token to whom, and what makes the ring slow.</p>
<p>It names an encrypted meter message as encrypted and does not open it. It does not read wireless M-Bus.</p>
<h3 id="vehicle-buses">Vehicle buses</h3>
<p>It reads LIN, a K-line, and the adapters that use SLCAN or ELM327 commands. A DBC file gives names and units to CAN signals, and an LDF file does this for LIN.</p>
<p>It names on-board diagnostics, UDS, KWP2000 and SAE J1939 data. One panel shows the values. A second panel lists the IDs on the bus and the bytes that change.</p>
<p>On a port that reports no breaks, LIN frames are found by the zero byte, the sync byte and the ID. The plugin does not read CANopen, NMEA 2000 or KW1281.</p>
<h3 id="access-and-payment">Access and payment</h3>
<p>It reads OSDP door readers, ccTalk and SSP cash devices, and the PN532 NFC module. A panel lists the OSDP readers and says what an installer must correct, such as cards that a reader sends without encryption.</p>
<p>The plugin hides card numbers unless you choose to show them. It always hides PINs and keys. The bytes stay in the traffic and in a recording.</p>
<p>It does not open encrypted messages. It does not read MDB or the ZVT protocol of card terminals.</p>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<h2 id="what-moves">What moved from Protocol decoding and triggers</h2>
<p>Up to Pro 1.0.0-rc.2, four decoders were in Protocol decoding and triggers. They are now in the plugin of their field.</p>
<div class="vss-table"><table>
<thead><tr><th scope="col">Decoder</th><th scope="col">Plugin that has it now</th></tr></thead>
<tbody>
<tr><th scope="row">DMX512</th><td>Stage and lighting</td></tr>
<tr><th scope="row">MIDI</th><td>Stage and lighting</td></tr>
<tr><th scope="row">NMEA 0183</th><td>Navigation and drones</td></tr>
<tr><th scope="row">LIN</th><td>Vehicle buses</td></tr>
</tbody></table></div>
<p>If a port used one of these decoders in an earlier release, choose <strong>Decode as...</strong> on that port again after the update.</p>
<ul class="vss-links"><li><a href="../">What Pro adds</a></li><li><a href="../protocol-decoding/">Protocol decoding and triggers</a></li><li><a href="../../guide/plugins/#decoding-traffic">Decoding traffic in the guide</a></li></ul>
</div></section>

<section class="icl-section icl-cta"><div class="icl-wrap">
<h2>Tell us which protocol you need</h2>
<p class="icl-lead">Pro costs $49.99 USD per seat, and you pay once. You get a year of support and new versions. A seat is two computers.</p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a href="../">What else Pro adds</a></div>
</div></section>
