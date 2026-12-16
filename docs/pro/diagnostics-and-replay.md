---
template: marketing.html
title: Diagnostics and replay
title_tag: "Diagnostics and replay, a Pro plugin: Virtual Serial Studio"
description: "Record the ports you choose, blank out what you must not share, add the recording to a support bundle, and play it back at its original or a scaled timing. A Pro plugin."
---
<!-- OWNER DECISION: the facts on this page come from plugins/README.md ("Diagnostics and replay") and plugins/diagnostics/plugin.json of the Pro repository (plugin com.virtualserialstudio.diagnostics 1.0.0, in the Pro release 1.0.0-beta.8), and from a run of the signed plugin in the development version of Studio (c5f0d903). WHAT THAT RUN SHOWED. (1) The Recorder works and writes a recording. The support bundle dialog offers the plugin sections Recorded traffic and Your notes. (2) Studio cannot ask for a recording file in its window yet (Plugins says: Nothing can be added from here yet). So a replay cannot start from the window, and the page marks replay as Planned. Recorded device is Planned for the same reason. The open Pro pull request #54 and Studio pull request #453 are meant to change this. Do not describe them as available until they are merged and released. (3) Studio does not show the status bar chip Recording for a real plugin, although docs/user-guide/plugins.md says it does, so this page does not mention it. (4) In the support bundle dialog, the field Filler for blanked bytes starts as a NUL character and the plugin refuses it, so Recorded traffic is not added until a person types 00. This is a Studio fault that the page does not mention. Fix it before customers use the page. The comparison with Community is checked against docs/solutions/capture-and-analysis.md. -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-crumb"><a href="../">Pro</a> / Diagnostics and replay</p>
<h1>Diagnostics and replay</h1>
<p class="icl-lead">Keep a problem, and share only what you choose. The plugin records the ports and links that you name. It adds the recording to a support bundle, with the private parts blanked out.</p>
<p><span class="vss-chip vss-chip--ok">In Pro 1.0.0-beta.8</span> <span class="vss-chip">Pro and Enterprise</span></p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a class="icl-button icl-button--ghost" href="../../pricing/">See pricing</a></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-text">
<h2>Record the ports you choose</h2>
<p>Community saves a capture with <strong>Export capture</strong>, in whole milliseconds, and plays it back with <code>vss_cli play</code>. That is enough to keep a log. It does not help when you must send the log to someone else, and you must not send everything in it.</p>
<p>Diagnostics and replay adds a <strong>Recorder</strong>. You give it the ports and links to record, by name. When the recorder stops, it keeps the recording.</p>
<ul class="vss-ticks">
<li>Each place has its own file, with times in nanoseconds from one clock.</li>
<li>Set a limit in seconds or in MiB, or keep only the last minutes with a ring.</li>
<li>The recorder keeps the files in its own folder. It does not touch the rest of your files.</li>
</ul>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-row vss-row--flip">
<div>
<h2>Share the problem, not the secrets</h2>
<p>A support bundle gets two new sections from this plugin. <strong>Recorded traffic</strong> holds a recording. <strong>Your notes</strong> holds text that you write. Protocol decoding adds a third section, <strong>Decoded triggers</strong>. You see each section and choose whether to include it.</p>
<p>Before you share a recording, you can blank out what you must keep private:</p>
<ul class="vss-ticks">
<li><strong>Leave a port out.</strong> Choose <strong>Ports and links to include</strong>.</li>
<li><strong>Blank a time range.</strong> Write the place, an at sign, and the start and end in milliseconds, for example <code>COM7@1200-1900</code>.</li>
<li><strong>Blank a byte pattern.</strong> Write hex bytes, such as <code>0d0a;ff00</code>. A pattern that runs across two records is blanked too.</li>
</ul>
<p>A blank keeps its length and its times, and the index of the recording lists each one. The person who reads the recording sees what was removed, and the timing is still right. The section <strong>Recorded traffic</strong> is marked sensitive, so it is off until you tick it.</p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-support-bundle-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-support-bundle-light.png" width="458" height="826" alt="Part of the Create a support bundle window. Three sections that plugins add are ticked. Recorded traffic is added by Diagnostics and replay. Its fields are Ports and links to include, Time ranges to blank, Byte patterns to blank, Filler for blanked bytes and Recording. Your notes holds the text Meter reply had a wrong CRC. Decoded triggers is added by Protocol decoding and triggers."></picture><figcaption>Part of the support bundle window. The picture leaves out the sections that Studio adds itself.</figcaption></figure>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-text">
<h2>Play it back</h2>
<p>The plugin has a player. <strong>Replay a recording</strong> sends the bytes of one place onto a port. The engine of Studio keeps the time, so the replay is never early, and Studio reports how late it was.</p>
<p>The window of Studio cannot ask for a recording file yet, so you cannot start a replay from the window. <span class="vss-chip vss-chip--plan">Planned</span></p>
<ul class="vss-ticks">
<li><strong>Time scale</strong> runs from 0.01 to 100. A value of 1 is the original timing, 0.5 is twice as fast, and 10 is a tenth of the speed.</li>
<li>Choose what to play: what the place received, what it sent, or both.</li>
<li>Up to four replays can run at a time.</li>
<li>A second type, <strong>Replay a recording (plugin timing)</strong>, is for a host that cannot hand a timeline to the engine. Its timing is not exact.</li>
</ul>
<p>A fixture type, <strong>Recorded device</strong>, will play the bytes that a place received as a device on a port, with the recorded timing. Studio does not run it yet. <span class="vss-chip vss-chip--plan">Planned</span></p>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>An open format</h2>
<p>A recording is a folder. It has an index, <code>recording.json</code>, and one JSON Lines file for each place. The index holds the SHA-256 of each file and a list of the blanks. A reader refuses a recording with a newer format version, and refuses a path that leaves the folder.</p>
<p>You do not need this plugin to read the files. Any tool that reads JSON Lines can.</p>
</div>
<div>
<h2>You stay in charge</h2>
<p>The plugin asks to read your ports and links, and the data of the ones that you choose. It asks to add a section to a support bundle. It asks to send data on the ports that you replay on, and to keep its recordings in its own folder. It asks to read files only in a folder that you choose.</p>
<p>It checks its own licence. Without a valid licence it stays idle, and its status says why.</p>
</div>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<h2>What it does not do yet</h2>
<ul class="vss-ticks">
<li>Studio cannot ask for a recording file, so a replay cannot start from the window.</li>
<li>Studio does not run the <strong>Recorded device</strong> fixture yet.</li>
<li>The Pro release has files for Windows and Linux on x86-64. A file for macOS is not built.</li>
</ul>
<ul class="vss-links"><li><a href="../../solutions/capture-and-analysis/">Watch and record traffic</a></li><li><a href="../../guide/monitor-and-capture/">Monitor and capture in the guide</a></li><li><a href="../../guide/plugins/#plugins-in-the-rest-of-the-window">Plugins in the window</a></li></ul>
</div></section>

<section class="icl-section icl-section--tint icl-cta"><div class="icl-wrap">
<h2>Give support the real problem</h2>
<p class="icl-lead">Pro costs $49.99 USD per seat per year. A seat is two computers.</p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a href="../">What else Pro adds</a></div>
</div></section>
