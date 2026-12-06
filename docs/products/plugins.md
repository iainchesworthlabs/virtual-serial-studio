---
template: marketing.html
title: Plugins
title_tag: "Plugins for Virtual Serial Studio: Virtual Serial Studio"
description: "Plugins add decoders, generators and recording to Studio. You install one, decide whether to trust it and switch it on, and each runs apart from Studio."
---
<!-- OWNER DECISION: official plugins. The three plugins in the section "Official plugins" are taken from the plugin.json files of the Pro repository (virtual-serial-studio-pro, version 0.1.0, edition pro). None is released yet and the public host does not start every kind of plugin they use, so the page says Planned. Still needed: (1) the release in which each becomes available; (2) where a customer gets the plugin folder, since Studio never downloads a plugin (that repository plans a signed zip, a Windows installer and Linux packages, and nothing for macOS); (3) whether Enterprise is named beside Pro. When one is released, change its row and the Planned chip, and update docs/user-guide/limits.md, docs/editions.md, docs/pricing.md and docs/faq.md, which still say that no official plugin has been released. -->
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
<li><strong>A decoder</strong> reads the traffic of a port and shows the frames and events it finds in a window of its own, <strong>Tools, Decoded traffic...</strong>. Choose <strong>Decode as...</strong> on a port, pick the protocol, and the decoder starts. It only reads, and it never changes or delays your data.</li>
<li><strong>A generator</strong> sends traffic of its own onto a port.</li>
<li><strong>Recording and replay.</strong> A plugin you allow can record the data of the ports and links you name, and play one of its own recordings onto a port. While it does, the status bar says <strong>Reading data</strong> or <strong>Recording</strong>.</li>
<li><strong>Remote control.</strong> A plugin can ask to let another computer use this computer's ports. Studio asks you each time. It shows what the session can do and how long it will last. The question starts on <strong>Refuse</strong>.</li>
</ul>
<p>The plugin interface also has fixtures, link behaviours and connections to other tools. Studio does not run those yet. <span class="vss-chip vss-chip--plan">Planned</span></p>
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
<p>Official plugins are made and signed by Virtual Serial Studio. Every official plugin needs a licence, and the licence is what gives you access to them. It also brings support.</p>
<p>Three official plugins are in the Pro release 1.0.0-beta.1. It is a pre-release, and it goes with Studio v1.0.0-beta.1. We send the files to Pro customers, and they are not on the Downloads page. The release has a plugin folder, a Windows installer, a <code>.deb</code> package and a <code>.rpm</code> package for each plugin. These are for Windows and Linux on x86-64. A file for macOS is <span class="vss-chip vss-chip--plan">Planned</span></p>
</div>
<div class="vss-table"><table>
<thead><tr><th scope="col">Plugin</th><th scope="col">What it does for you</th><th scope="col">Edition</th></tr></thead>
<tbody>
<tr><th scope="row">Diagnostics and replay</th><td>Records the traffic of the ports and links you choose. It plays a recording back with its original timing or a scaled one. It can add a recording to a support bundle after you see it and remove what you do not want to share. The support bundle window of Studio does not ask a plugin for a section yet, and Studio does not run a Recorded device fixture yet. <span class="vss-chip vss-chip--plan">Planned</span></td><td>Pro</td></tr>
<tr><th scope="row">Protocol decoding and triggers</th><td>Reads the traffic of a port or link and decodes Modbus RTU, Modbus ASCII and NMEA 0183. It also decodes a protocol you write down in a description file, and Jandy AquaLink serial messages. It reports what does not fit the protocol and turns each finding into a trigger. The AquaLink decoder is not checked against a controller yet.</td><td>Pro</td></tr>
<tr><th scope="row">Remote control and monitoring</th><td>Lets one other, paired computer use this computer's ports over a TLS 1.3 connection that both computers check. Studio shows the pairing code and asks you before each session. You cannot yet control or watch another computer from this one in Studio. <span class="vss-chip vss-chip--plan">Planned</span></td><td>Pro</td></tr>
</tbody></table></div>
<ul class="vss-links"><li><a href="../../guide/plugins/#installing-the-official-plugins">Installing the official plugins</a></li><li><a href="../../pricing/">Pricing</a></li><li><a href="../../guide/licences/">Licences in the guide</a></li></ul>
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
