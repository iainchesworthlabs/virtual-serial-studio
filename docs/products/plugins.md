---
template: marketing.html
title: Plugins
title_tag: "Plugins for Virtual Serial Studio: Virtual Serial Studio"
description: "Plugins add decoders, generators and recording to Studio. You install one, decide whether to trust it and switch it on, and each runs apart from Studio."
---
<!-- OWNER DECISION: official plugins. The plugins in the section "Official plugins" are taken from the plugin.json files of the Pro repository (virtual-serial-studio-pro, edition pro). All fourteen are in the Pro release 1.0.0-rc.9. Each has a page under /pro/. The page says that a customer asks for the files through Support, since Studio never downloads a plugin; the owner may want another route. Still needed: (1) whether Enterprise is named beside Pro; (2) the macOS files, which the Pro repository does not make yet. -->
<!-- OWNER DECISION: how a plugin author gets the plugin API and a manifest guide. Today there is the plugin API reference in the developer pages and the design in docs/plugins.md; there is no SDK package beyond the licence reader in sdk/licence-reader. -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-eyebrow">Products</p>
<h1>Plugins</h1>
<p class="icl-lead">A plugin adds something to Studio, such as a decoder that reads a protocol in your traffic. You choose which plugins to install, you decide whether to trust each one, and each runs as a program of its own, apart from Studio. <span class="vss-chip vss-chip--ok">Plugin host in the packages</span></p>
<div class="icl-actions"><a class="icl-button" href="../../guide/plugins/">Plugins in the guide</a></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>What a plugin can add</h2>
<ul class="vss-ticks">
<li><strong>A decoder</strong> reads the traffic of a port and shows the frames it finds in the Monitor. <strong>Tools, Decoded traffic...</strong> also shows the events. Choose <strong>Decode as...</strong> on a port, pick the protocol, and the decoder starts. It only reads, and it never changes or delays your data.</li>
<li><strong>A generator</strong> sends traffic of its own onto a port.</li>
<li><strong>Recording and replay.</strong> A plugin you allow can record the data of the ports and links you name, and play one of its own recordings onto a port.</li>
<li><strong>A fixture</strong> is a device that a plugin makes at a port. Its tile is in the Plugins group of the toolbox, and the Add sheet asks for its settings.</li>
<li><strong>Remote control.</strong> A plugin can ask to let another computer use this computer's ports. Studio asks you each time. It shows what the session can do and how long it will last. The question starts on <strong>Refuse</strong>.</li>
</ul>
<p>The plugin interface also has link behaviours and connections to other tools. Studio does not run those yet. <span class="vss-chip vss-chip--plan">Planned</span></p>
</div>
<div>
<h2>Install, trust and switch one on</h2>
<ol>
<li>Get the plugin's folder from its author. Studio never downloads a plugin.</li>
<li>Open <strong>Tools, Plugins...</strong> and choose <strong>Add a plugin...</strong>. Studio looks into the folder and shows who made it and what its signature says. It copies nothing until you choose <strong>Add plugin</strong>.</li>
<li>If the author signed the plugin and you have their public key, choose <strong>More options</strong>.</li>
<li>Choose <strong>Import a key...</strong>.</li>
<li>Compare the fingerprint with the one that the author published.</li>
<li>Switch the plugin on. Studio asks first. The question lists the plugin's name, version, what it adds and each permission it asks for. It starts on <strong>Cancel</strong>.</li>
<li>Use what it adds, such as <strong>Decode as...</strong> on a port, or <strong>Add...</strong> in the plugin's own page.</li>
</ol>
<p>An administrator can install a plugin for everyone on a computer and can limit a computer to official plugins.</p>
</div>
</div>
<ul class="vss-links"><li><a href="../../guide/plugins/#deciding-about-a-plugin">Deciding about a plugin</a></li><li><a href="../../guide/plugins/#accepting-an-authors-key">Accepting an author's key</a></li><li><a href="../../guide/plugins/#adding-and-removing-a-plugin">Adding and removing a plugin</a></li><li><a href="../../guide/plugins/#decoding-traffic">Decoding traffic</a></li></ul>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>You stay in charge</h2>
<p>A plugin runs as a program of its own, apart from Studio. It runs only after you decide to trust that version of it. A signed plugin shows who made it, and Studio asks again if its files change.</p>
<p>The list in <strong>Tools, Plugins...</strong> has a row for each plugin. The row shows who stands behind the plugin and what it adds. It also shows what the plugin is allowed to do and how far Studio keeps it apart from your files.</p>
</div>
<div>
<h2>Who made it</h2>
<ul class="vss-ticks">
<li><strong>Official:</strong> signed by Virtual Serial Studio, and the only plugins that show its badge.</li>
<li><strong>Signed by an author:</strong> signed with a key that you or your administrator accepted.</li>
<li><strong>Signed with an unknown key:</strong> the author's key is not on this computer, so Studio cannot check the signature.</li>
<li><strong>Unsigned:</strong> nobody signed it, so Studio cannot tell who made it or whether it was changed.</li>
</ul>
</div>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2 id="official-plugins">Official plugins</h2>
<p>Official plugins are made and signed by Virtual Serial Studio. Every official plugin needs a licence, and the licence is what gives you access to them. It also brings support. <a href="../../pro/">What Pro adds</a> says what each plugin does for you.</p>
<p>Fourteen official plugins are in the Pro release 1.0.0-rc.9. It is a pre-release, and it goes with Studio v1.0.0-rc.9. The table shows five of them, and then the other nine in two groups.</p>
<p>We send the files to Pro customers, and they are not on the Downloads page. The release has a zip file with the plugin folder for each plugin. It also has one Windows installer, one <code>.deb</code> package and one <code>.rpm</code> package that hold all the plugins, for Windows and Linux on x86-64. A file for macOS is <span class="vss-chip vss-chip--plan">Planned</span></p>
<p>On Linux, the plugins of 1.0.0-rc.8 need a newer system than Studio. They need the C++ library from GCC 15 or newer, which Ubuntu 26.04 has. They do not start on Ubuntu 24.04 or Debian 13.</p>
</div>
<div class="vss-table"><table>
<thead><tr><th scope="col">Plugin</th><th scope="col">What it does for you</th><th scope="col">Edition</th></tr></thead>
<tbody>
<tr><th scope="row"><a href="../../pro/diagnostics-and-replay/">Diagnostics and replay</a></th><td>Records the traffic of the ports and links you choose. It can add a recording to a support bundle after you see it, and blank out what you do not want to share. The plugin has a player for a recording, with its original timing or a scaled one. You start it from the Recorder tab. A fixture, Recorded device, plays a recording as a device on a port.</td><td>Pro</td></tr>
<tr><th scope="row"><a href="../../pro/protocol-decoding/">Protocol decoding and triggers</a></th><td>Reads the traffic of a port or link and decodes Modbus RTU and Modbus ASCII. It also decodes a protocol you write down in a description file, and Jandy AquaLink serial messages. It reports what does not fit the protocol and turns each finding into a trigger. The AquaLink decoder is not checked against a controller yet.</td><td>Pro</td></tr>
<tr><th scope="row"><a href="../../pro/remote-control/">Remote control and monitoring</a></th><td>Lets one other, paired computer use this computer's ports over a TLS 1.3 connection that both computers check. Studio shows the pairing code and asks you before each session. Tools, Remote computer... in Studio controls or watches the other computer. Recording on the other computer is <span class="vss-chip vss-chip--plan">Planned</span></td><td>Pro</td></tr>
<tr><th scope="row"><a href="../../pro/advanced-fixture/">Advanced fixture</a></th><td>A scripted device for your bench. It answers by rule, with states, timing, damage, line faults and control lines. It sends output on a schedule, and it checks what your program sends.</td><td>Pro</td></tr>
<tr><th scope="row"><a href="../../pro/board-production/">Board production</a></th><td>Makes a batch of ESP32 or Beken boards. Each board gets its program, its serial number and its settings, and then a test. It is not checked with a full batch of real boards yet.</td><td>Pro</td></tr>
<tr><th scope="row"><a href="../../pro/more-plugins/#for-one-field-of-work">Plugins for one field of work</a></th><td>Stage and lighting, Navigation and drones, Embedded links, Buildings and metering, Vehicle buses, and Access and payment. Each one adds the protocols of its field to <strong>Decode as...</strong>, and has a panel. They are not checked against real equipment yet.</td><td>Pro</td></tr>
<tr><th scope="row"><a href="../../pro/more-plugins/#for-any-protocol">Plugins for any protocol</a></th><td>Protocol detective works out a protocol that you do not know. Bus health measures the devices on a bus. Golden run compares each run with a good run. They are not checked against real equipment yet.</td><td>Pro</td></tr>
</tbody></table></div>
<ul class="vss-links"><li><a href="../../pro/">What Pro adds</a></li><li><a href="../../guide/plugins/#installing-the-official-plugins">Installing the official plugins</a></li><li><a href="../../pricing/">Pricing</a></li><li><a href="../../guide/licences/">Licences in the guide</a></li></ul>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-intro">
<h2>How plugins are kept safe</h2>
<p>A signature shows who made a plugin and that its files are unchanged. It does not show that the plugin is safe. A plugin runs only after you decide. The host also runs it apart from your files where the computer allows it.</p>
</div>
<ul class="vss-ticks">
<li><strong>Windows:</strong> a plugin runs in a sandbox of its own. It can read its own folder. It can write its own data folder and no other file of yours. It has no network unless you allow that permission.</li>
<li><strong>Linux and macOS:</strong> Studio does not keep a plugin apart yet, and the Plugins page says so. An official plugin runs without that. Any other plugin runs only if you choose <strong>Run without isolation...</strong> for that version, where your administrator allows it.</li>
</ul>
<p>If you write plugins, the messages between a plugin and Studio are in the plugin API reference.</p>
<ul class="vss-links"><li><a href="../../developers/plugin-api/">The plugin API</a></li><li><a href="../../guide/plugins/">Plugins in the guide</a></li><li><a href="../../guide/limits/#what-does-not-exist-yet">What does not exist yet</a></li></ul>
</div></section>
