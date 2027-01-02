---
template: marketing.html
title: Board production
title_tag: "Board production, a Pro plugin: Virtual Serial Studio"
description: "Write a batch of ESP32 and Beken boards from Studio. Each board gets its program, its serial number and its settings, and then a test. The record says which boards passed. A Pro plugin."
---
<!-- OWNER DECISION: the owner put this plugin in the scope of Pro 1.0.0 on 2027-01-02. The facts on this page come from plugins/board-production/README.md and plugin.json of the Pro repository (plugin com.virtualserialstudio.board-production 1.0.0, in the Pro release 1.0.0-rc.9). It needs plugin API 1.5, which is in Studio v1.0.0-rc.9 or later. The pictures show the panel of the plugin with simulated BK7231N chips. The times are from one ESP32-C6 and one ESP32-S3 on Windows, with a first version of the plugin. No batch of real boards and no write to a real Beken chip has been done, and the page says so. -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-crumb"><a href="../">Pro</a> / Board production</p>
<h1>Board production</h1>
<p class="icl-lead">Make a batch of ESP32 or Beken boards. Each board gets its program, its serial number and its settings. Then the plugin does a test of the board and keeps the result.</p>
<p><span class="vss-chip vss-chip--ok">In the Pro 1.0.0 release candidate</span> <span class="vss-chip">Pro and Enterprise</span></p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a class="icl-button icl-button--ghost" href="../../pricing/">See pricing</a></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-row">
<div>
<h2>One panel for the full batch</h2>
<p>You describe the product one time, in a job. A job is a folder with the program files and one JSON file. Connect the boards, and click <strong>Start</strong>. You can use a maximum of 16 serial devices at the same time.</p>
<ul class="vss-ticks">
<li>It writes the program files and compares the flash memory with them.</li>
<li>It gives each board the next serial number, and continues at the correct number after the computer restarts.</li>
<li>It writes settings that are different for each board, such as a name or a key.</li>
<li>It sends commands to the new program and compares the answers. A number can have limits.</li>
<li>It keeps a record of the batch. You can save it as CSV or as JUnit XML.</li>
</ul>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-board-production-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-board-production-light.png" width="1040" height="760" alt="The panel Board production with three stations. A card says to disconnect the power of the board, wait 1 second, and connect the power again. In the list, one board passed as PLUG-002 and two stations show Action necessary. The job Smart plug 1.4 has 50 units, PLUG-001 to PLUG-050."></picture><figcaption>Three stations with simulated boards. The card says what to do next.</figcaption></figure>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-row vss-row--flip">
<div>
<h2>It tells you what to do next</h2>
<p>A card in the panel gives the next step: which board to start again, and how. If a chip does not respond in 20 seconds, the card says which connections to examine, and in which sequence.</p>
<p>After a board, the station can wait for the next one and start automatically. Your hands stay on the boards.</p>
<p>If you connect an ESP32 that passed before, the plugin knows its MAC address and does not write to it. It knows a Beken board by the settings that it wrote.</p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-board-no-answer-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-board-no-answer-light.png" width="1040" height="760" alt="The panel Board production while a chip does not respond. The card says that the adapter received no data. It lists the power, the TX and RX wires and the ground to examine, and gives the pins of a CB3S module."></picture><figcaption>A simulated board that does not respond. The card lists the connections to examine.</figcaption></figure>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2>The Boards plugin, and what this adds</h2>
<p>The <strong>Boards</strong> plugin is free, and its source is public. It is for one board on your desk: find its type, make a backup, write a program and read its log. Board production is for the tenth board and the hundredth.</p>
</div>
<div class="vss-table"><table>
<thead><tr><th scope="col">The job</th><th scope="col">Boards</th><th scope="col">Board production</th></tr></thead>
<tbody>
<tr><th scope="row">Write a program</th><td>One file, to one board.</td><td>A maximum of 32 files, to each board of the batch.</td></tr>
<tr><th scope="row">Make a backup and restore it</th><td>Yes.</td><td>No.</td></tr>
<tr><th scope="row">Serial numbers and settings</th><td>No.</td><td>A number and settings for each board, from a pattern or a CSV file.</td></tr>
<tr><th scope="row">Test the board</th><td>Read the log.</td><td>Commands, answers and limits. Each board passes or fails.</td></tr>
<tr><th scope="row">Keep a record</th><td>A name for each board.</td><td>A record of each unit, with CSV and JUnit XML.</td></tr>
</tbody></table></div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>Which chips</h2>
<p>ESP32, ESP32-S2, S3, C2, C3, C5, C6, C61, H2 and P4 from Espressif, and BK7231N and BK7231T from Beken.</p>
<p>The program files are <code>.bin</code> files, or UF2 files from LibreTiny or ESPHome for a Beken chip. If a file is for a different chip, the plugin does not open the job.</p>
</div>
<div>
<h2>What it does not touch</h2>
<p>The plugin never writes eFuses. It does not write to a chip with secure boot or flash encryption. It never writes to the start-up program of a BK7231T, because you cannot repair a board without it.</p>
<p>The record and the results do not contain the passwords of the settings. The plugin writes them only to the board.</p>
</div>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<h2>What to know first</h2>
<ul class="vss-ticks">
<li>It needs Studio v1.0.0-rc.9 or later, and a Pro licence.</li>
<li>An early version wrote and tested one real ESP32-C6 in 6.7 seconds and one real ESP32-S3 in 6.2 seconds. The Beken chips are tested with simulated chips only. The other ESP32 chips are not tested yet.</li>
<li>A full batch of real boards and a real Beken chip are not tested yet. Try it with a few boards first.</li>
<li>A Beken chip listens only for a moment after it starts. You start each board again by hand, unless RTS of the adapter is connected to CEN of the chip.</li>
<li>Without settings in the job, the plugin cannot know a Beken board that comes a second time.</li>
<li>A job has a maximum of 10,000 units.</li>
</ul>
<ul class="vss-links"><li><a href="../">What Pro adds</a></li><li><a href="../../products/plugins/#official-plugins">Official plugins</a></li><li><a href="../../guide/plugins/#installing-the-official-plugins">Installing the official plugins</a></li></ul>
</div></section>

<section class="icl-section icl-section--tint icl-cta"><div class="icl-wrap">
<h2>Make the next batch from Studio</h2>
<p class="icl-lead">Pro costs $49.99 USD per seat, and you pay once. You get a year of support and new versions. A seat is two computers.</p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a href="../">What else Pro adds</a></div>
</div></section>
