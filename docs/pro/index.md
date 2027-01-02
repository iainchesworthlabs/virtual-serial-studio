---
template: marketing.html
title: What Pro adds
title_tag: "What Pro adds: official plugins for Virtual Serial Studio"
description: "Fourteen official plugins for Studio: find faults in a protocol, stand in for a device, record a problem, reach a bench, make boards, and read the protocols of your field. $49.99 USD per seat, paid once."
---
<!-- OWNER DECISION: this section sells the official plugins of the Pro repository (virtual-serial-studio-pro). The text is taken from the plugin READMEs and manifests, and from the release acceptance run in Studio v1.0.0-beta.9. Thirteen plugins are in the Pro release candidates from 1.0.0-rc.3, and Board production from 1.0.0-rc.9. The price is the one on the Pricing page ($49.99 USD per seat, paid once, decided by the owner on 2026-12-25). The trial and the support terms are still undecided, so the page says "ask us" and "details on request", as the Pricing page does. The nine plugins of the section "Nine more plugins" have not run with real equipment, and the page says so. -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-eyebrow">Pro</p>
<h1>What Pro adds</h1>
<p class="icl-lead">Community is the whole of Studio, and it is free. Pro adds fourteen official plugins. They find faults in a protocol, stand in for a device, and record a problem and share it. They also reach a bench on another computer, and make a batch of boards. Nine of them read the protocols of one field of work, or help with any protocol.</p>
<div class="icl-actions"><a class="icl-button" href="../support/#talk-to-us">Contact sales</a><a class="icl-button icl-button--ghost" href="../pricing/">Compare the editions</a></div>
<ul class="icl-tags"><li>$49.99 USD per seat, paid once</li><li>A year of support and new versions</li><li>A seat is two computers</li><li>Windows and Linux</li></ul>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2>Five jobs</h2>
<p>Each plugin runs as a program of its own, apart from Studio. Virtual Serial Studio signs the official plugins. Each one shows what it asks to do before you switch it on.</p>
</div>

<div class="vss-row">
<div>
<h3>Find the faulty frame</h3>
<p>Studio shows bytes. Protocol decoding and triggers shows frames. Choose <strong>Decode as...</strong> on a port or a link and pick a protocol. The Monitor then shows each frame with its name and its values.</p>
<p>The plugin marks what does not fit. Examples are a wrong CRC, a reply that never came, a reply that does not match its request, and a value out of range. It only reads. It never changes or delays your data.</p>
<ul class="vss-ticks">
<li>Decoders for Modbus RTU, Modbus ASCII and Jandy AquaLink. <a href="more-plugins/">Six more plugins</a> have the decoders for lighting, navigation, modems, meters, vehicles and door readers.</li>
<li>Write your own protocol down in a JSON file, and Studio decodes that too.</li>
<li>Each problem becomes a trigger. A rule can keep the traffic around it.</li>
</ul>
<p>The AquaLink decoder is not checked against a controller yet. The plugin page says more.</p>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span></p>
<ul class="vss-links"><li><a href="protocol-decoding/">Protocol decoding and triggers</a></li></ul>
</div>
<figure class="vss-shot"><picture><source srcset="../images/site/pro-decoded-monitor-dark.png" media="(prefers-color-scheme: dark)"><img src="../images/site/pro-decoded-monitor-light.png" width="1440" height="900" alt="The Studio window in Advanced mode. The canvas joins the fixtures master and meter. The Inspector of master has the section Decoding, which names the decoder Protocol from a description, 9 messages and 2 problems. The Monitor is set to Decoded. It lists a read request and its reply, an exception with code 2, and a write request and its reply. The last row but one is a frame with a wrong check value."></picture><figcaption>Modbus RTU frames in the Decoded view of the Monitor. The last row but one is a reply with a wrong CRC.</figcaption></figure>
</div>

<div class="vss-row vss-row--flip">
<div>
<h3>Stand in for the device</h3>
<p>Community can echo bytes, send a line at a set rate and answer from a short rule file. Advanced fixture is a scripted device. It keeps a state, answers after the delay that you choose, and sends a heartbeat on a schedule.</p>
<p>It can also damage a reply on purpose, raise a line fault or set a control line. It checks what your program sends and writes the result as JUnit XML.</p>
<ul class="vss-ticks">
<li>Seven presets give you a start, from an AT modem to a Modbus RTU slave.</li>
<li>The same scenario, seed and input give the same output on every system.</li>
<li>Write the behaviour in a JSON scenario file. The plugin reads it again when it changes.</li>
<li>Choose the preset or the scenario file in the Studio window, when you add the fixture.</li>
</ul>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span></p>
<ul class="vss-links"><li><a href="advanced-fixture/">Advanced fixture</a></li></ul>
</div>
<figure class="vss-shot"><picture><source srcset="../images/site/pro-fixture-conversation-dark.png" media="(prefers-color-scheme: dark)"><img src="../images/site/pro-fixture-conversation-light.png" width="1440" height="900" alt="The Studio window at the Advanced level. The canvas joins dmm, Fixture (mock), to ttyVSS0, a port at /dev/pts/0, with a line marked two-way. The Monitor, filtered to dmm, shows six rows. AT+CSQ gets a reply that ends in OK. ATD5551234 gets CONNECT 9600 about 1.35 seconds later, and +++ gets OK 1 second later."></picture><figcaption>Advanced fixture as an AT modem. The status bar reads Pro.</figcaption></figure>
</div>

<div class="vss-row">
<div>
<h3>Keep the problem, and share only what you choose</h3>
<p>Diagnostics and replay records the ports and links that you choose. Blank out what you must not share, and add the recording to a support bundle.</p>
<p>The plugin also has a player that sends a recording back at its original timing or at a scaled one. You start it from the Recorder tab. A fixture, <strong>Recorded device</strong>, plays a recording as a device on a port.</p>
<ul class="vss-ticks">
<li>Times are in nanoseconds, from one clock.</li>
<li>Leave out a port, blank a time range or blank a byte pattern. A blank keeps its length and its times.</li>
<li>The recording format is open, and each file has a SHA-256.</li>
</ul>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span></p>
<ul class="vss-links"><li><a href="diagnostics-and-replay/">Diagnostics and replay</a></li></ul>
</div>
<figure class="vss-shot"><picture><source srcset="../images/site/pro-support-bundle-dark.png" media="(prefers-color-scheme: dark)"><img src="../images/site/pro-support-bundle-light.png" width="638" height="686" alt="Part of the Create a support bundle window. Three sections that plugins add are ticked. Recorded traffic is added by Diagnostics and replay. Its fields are Ports and links to include, Time ranges to blank, Byte patterns to blank, Filler for blanked bytes and Recording. Your notes holds the text Meter reply had a wrong CRC. Decoded triggers is added by Protocol decoding and triggers."></picture><figcaption>Part of the support bundle window, with the sections that two plugins add.</figcaption></figure>
</div>

<div class="vss-row vss-row--flip">
<div>
<h3>Reach the bench from another computer</h3>
<p>Pair one other computer with this one. <strong>Tools, Remote computer...</strong> then shows the ports and the events of the other Studio. When its owner allows it, you can also show its traffic, send bytes, make ports and link them.</p>
<p>The connection is TLS 1.3, and each computer checks the key of the other. You pair the two computers one time, with a code that works one time.</p>
<ul class="vss-ticks">
<li>The owner of the ports approves each session. The question starts on <strong>Refuse</strong>.</li>
<li>One seat is two computers, so one licence covers both ends.</li>
<li>Recording on the other computer is <span class="vss-chip vss-chip--plan">Planned</span></li>
</ul>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span></p>
<ul class="vss-links"><li><a href="remote-control/">Remote control and monitoring</a></li></ul>
</div>
<figure class="vss-shot"><picture><source srcset="../images/site/pro-remote-pairing-dark.png" media="(prefers-color-scheme: dark)"><img src="../images/site/pro-remote-pairing-light.png" width="700" height="520" alt="The dialog Code from a plugin. It says that Remote control and monitoring asks you to read a pairing code. The code box starts with vsspair1, and grey bars hide the rest of the code. Under it, the dialog says how long the code is good for, and that Studio does not keep the code. The buttons are Copy and Close."></picture><figcaption>The pairing dialog of a test computer. The picture hides the code. A code works once, and for five minutes.</figcaption></figure>
</div>

<div class="vss-row">
<div>
<h3>Make a batch of boards</h3>
<p>Board production writes ESP32 and Beken boards on a maximum of 16 serial devices at the same time. Each board gets its program, its serial number and its settings.</p>
<p>Then the plugin sends commands to the board and compares the answers. The record says which boards passed.</p>
<ul class="vss-ticks">
<li>A card says what to do next, and which wires to examine when a chip does not respond.</li>
<li>Each board gets the next serial number, also after the computer restarts.</li>
<li>Save the results as CSV or as JUnit XML.</li>
</ul>
<p>It is not checked with a full batch of real boards yet. The plugin page says more.</p>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span></p>
<ul class="vss-links"><li><a href="board-production/">Board production</a></li></ul>
</div>
<figure class="vss-shot"><picture><source srcset="../images/site/pro-board-production-dark.png" media="(prefers-color-scheme: dark)"><img src="../images/site/pro-board-production-light.png" width="1040" height="760" alt="The panel Board production with three stations. A card says to disconnect the power of the board, wait 1 second, and connect the power again. In the list, one board passed as PLUG-002 and two stations show Action necessary."></picture><figcaption>Board production with three simulated boards.</figcaption></figure>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2>Nine more plugins</h2>
<p>Six plugins read the protocols of one field of work, and three help with any protocol. They are not checked against real equipment yet.</p>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span></p>
</div>
<div class="vss-two">
<ul class="vss-ticks">
<li><strong>Protocol detective</strong> proposes how an unknown protocol works.</li>
<li><strong>Bus health</strong> finds the device that slows or damages a bus.</li>
<li><strong>Golden run</strong> compares each run with a good run, and says pass or fail.</li>
<li><strong>Stage and lighting</strong> reads DMX512 with RDM, ENTTEC DMX USB Pro and MIDI.</li>
<li><strong>Navigation and drones</strong> reads NMEA 0183, AIS, UBX, RTCM 3, MAVLink, CRSF and SBUS.</li>
</ul>
<ul class="vss-ticks">
<li><strong>Embedded links</strong> reads modems, PPP, SLIP, COBS, Bluetooth HCI and the ESP bootloader.</li>
<li><strong>Buildings and metering</strong> reads BACnet MS/TP, M-Bus, DLMS/COSEM, P1 and other meter formats.</li>
<li><strong>Vehicle buses</strong> reads LIN, a K-line, and SLCAN and ELM327 adapters.</li>
<li><strong>Access and payment</strong> reads OSDP door readers, ccTalk and SSP cash devices, and PN532.</li>
</ul>
</div>
<figure class="vss-shot"><picture><source srcset="../images/site/pro-plugins-list-dark.png" media="(prefers-color-scheme: dark)"><img src="../images/site/pro-plugins-list-light.png" width="1040" height="760" alt="The Plugins window, with 13 on. The plugins are in groups. Decode has seven plugins. Analyse has Bus health, Golden run and Protocol detective. The groups Record and replay, Simulate, and Other computers have one plugin each."></picture><figcaption>Tools, Plugins... with the thirteen official plugins of 1.0.0-rc.8 on.</figcaption></figure>
<ul class="vss-links"><li><a href="more-plugins/">What each of the nine plugins does</a></li></ul>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-intro">
<h2>The same job, by hand and with Pro</h2>
<p>Community does every one of these jobs. Pro does them with less work, and it keeps the result.</p>
</div>
<div class="vss-table"><table>
<thead><tr><th scope="col">The job</th><th scope="col">By hand</th><th scope="col">With Pro</th></tr></thead>
<tbody>
<tr><th scope="row">Is this frame valid?</th><td>Count the bytes. Work out the CRC. Look up the function code.</td><td>The decoder checks the CRC, the function, the lengths and the ranges, and says which check failed.</td></tr>
<tr><th scope="row">The device is not here</th><td>Write a script that plays the device. Change it each time the device changes.</td><td>Choose a preset, or write a scenario file once. It gives the same answers on every run.</td></tr>
<tr><th scope="row">Show support the fault</th><td>Describe it in a message. Send a log that holds more than you want to share.</td><td>Send a recording with the private parts blanked out, in a support bundle.</td></tr>
<tr><th scope="row">Make fifty boards</th><td>Write each board with a tool. Keep the serial numbers in a list. Test each board yourself.</td><td>Connect each board. The plugin writes it, gives it a number, tests it and keeps the result.</td></tr>
<tr><th scope="row">Check a bench in another room</th><td>Go to the bench.</td><td>Pair the two computers, and use Studio on the bench from your desk.</td></tr>
</tbody></table></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2>One fault, four plugins</h2>
<p>An example of how the plugins work together. A customer reports that a Modbus link loses replies.</p>
</div>
<ol class="vss-steps">
<li><h3>Record</h3><p>Diagnostics and replay records the link while the fault happens. The recording keeps the time of every byte.</p></li>
<li><h3>Read</h3><p>Protocol decoding turns the bytes into frames. It marks each frame with a wrong CRC and each request that has no reply.</p></li>
<li><h3>Reproduce</h3><p>Advanced fixture plays the device on your bench, with the same late and damaged replies. Your program meets the fault again.</p></li>
<li><h3>Share</h3><p>Blank out what is private and add the recording to a support bundle. The next person starts from the same bytes.</p></li>
</ol>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-intro">
<h2>What you pay, and what you risk</h2>
<p>Pro costs $49.99 USD per seat, and you pay once. You get a year of support and new versions. A seat is two computers. Enterprise is the same plugins with terms written for your organisation.</p>
</div>
<div class="vss-two">
<ul class="vss-ticks">
<li><strong>No server and no activation.</strong> Studio checks your licence file on your computer. It sends nothing about you or your computer.</li>
<li><strong>Nothing is locked.</strong> When your year ends, the official plugins that we released in that year continue to work. Your ports, setups and files stay as they are.</li>
<li><strong>Studio stays free.</strong> A licence never limits ports, setups, captures or files. It covers the official plugins and support.</li>
</ul>
<ul class="vss-ticks">
<li><strong>You decide about each plugin.</strong> Switching one on shows what it asks to do. The question starts on <strong>Cancel</strong>.</li>
<li><strong>Signed and kept apart.</strong> Each plugin is signed by Virtual Serial Studio. On Windows it runs in a sandbox of its own.</li>
<li><strong>A release candidate today.</strong> The Pro release is a pre-release, and this site says what is not finished. Pro customers get the files from us.</li>
</ul>
</div>
<ul class="vss-links"><li><a href="../pricing/">Pricing and editions</a></li><li><a href="../licensing/">How a licence file works</a></li><li><a href="../products/plugins/">How plugins are kept safe</a></li></ul>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<h2>Questions about Pro</h2>
<div class="icl-faq">
<details><summary>Do I need Pro to use Studio?</summary><p>No. Community is the whole of Studio, and it is free under the GPL. Pro adds a licence file, the official plugins and support.</p></details>
<details><summary>Can I try Pro first?</summary><p>Ask us. The terms of a trial are not fixed yet. You can try Studio itself today, because Community is the whole application. <a href="../support/#talk-to-us">Talk to us</a>.</p></details>
<details><summary>How do I get the plugins?</summary><p>Studio never downloads a plugin. We send the files to Pro customers, with the licence file. The files are a Windows installer and a Linux package that hold all the plugins, or a zip file for each plugin. <a href="../guide/plugins/#installing-the-official-plugins">Installing the official plugins</a>.</p></details>
<details><summary>Which systems do the plugins run on?</summary><p>Windows and Linux, on x86-64. On Linux, they need a newer system than Studio, such as Ubuntu 26.04. They do not start on Ubuntu 24.04 or Debian 13. A file for macOS is <span class="vss-chip vss-chip--plan">Planned</span> On Windows, Studio runs each plugin in a sandbox. On Linux, Studio does not keep a plugin apart yet. The Plugins page says so for each plugin.</p></details>
<details><summary>What happens after the first year?</summary><p>The official plugins that we released in your year continue to work, and you pay nothing more for them. Support and new versions stop, and Studio shows the Community edition. A plugin that we release later needs a current licence. Your ports, setups and files are not lost or locked.</p></details>
<details><summary>What does Enterprise add?</summary><p>Enterprise has no plugin of its own. It adds terms written for your organisation: the number of seats and computers, for how long, and a support agreement. <a href="../pricing/">Pricing</a>.</p></details>
</div>
</div></section>

<section class="icl-section icl-section--tint icl-cta"><div class="icl-wrap">
<h2>Talk to us about Pro</h2>
<p class="icl-lead">Tell us which edition you want and how many people and computers will use it. We tell you what happens next.</p>
<div class="icl-actions"><a class="icl-button" href="../support/#talk-to-us">Contact sales</a><a href="../pricing/">Compare the editions</a></div>
</div></section>
