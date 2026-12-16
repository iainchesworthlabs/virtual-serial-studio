---
template: marketing.html
title: Advanced fixture
title_tag: "Advanced fixture, a Pro plugin: Virtual Serial Studio"
description: "A scripted device for your bench. It answers by rule, keeps a state, damages a reply on purpose, raises line faults, and checks what your program sends. A Pro plugin."
---
<!-- OWNER DECISION: the facts on this page come from plugins/advanced-fixture/README.md and plugin.json of the Pro repository (plugin com.virtualserialstudio.advanced-fixture 1.0.0, merged on 2026-12-16 in #53), and from a run of the plugin in Studio v1.0.0-beta.8 by the session that wrote it. The plugin is in no Pro release yet, so the page says "Next Pro beta". It needs a Studio that offers the capability fixture in the window, which is v1.0.0-beta.8 or later. The command line does not offer it. Change the chip and those sentences when a Pro release holds it. THREE THINGS TO KNOW. (1) Studio v1.0.0-beta.8 asks only for the port when you add the fixture. The window has no field for the preset, the scenario file, the start or the reload, so the page says that choosing them in the window is Planned. (2) The pictures show a pre-release build of the plugin, run without isolation in a Linux test setup. Studio shows it as Unsigned and shows the Community edition. Replace them with pictures of the signed release when it exists. (3) The scenario and the JUnit result on the page are the files of that run, accepted by the plugin's own scenario loader. The README of the plugin has an example check, never ERROR*, that does not match ERROR 7. The wildcard inside a pattern is {*}. The page uses ERROR{*}. The comparison with Community is checked against docs/user-guide/command-line.md ("vss_cli respond") and docs/user-guide/adding-ports.md ("Mock fixture"). -->
<section class="vss-head"><div class="icl-wrap">
<p class="icl-crumb"><a href="../">Pro</a> / Advanced fixture</p>
<h1>Advanced fixture</h1>
<p class="icl-lead">A scripted device for your bench. It answers like your device, sends output on a schedule, fails on purpose, and checks what your program sends.</p>
<p><span class="vss-chip vss-chip--next">Next Pro beta</span> <span class="vss-chip">Pro and Enterprise</span></p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a class="icl-button icl-button--ghost" href="../../pricing/">See pricing</a></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-row">
<div>
<h2>A device that behaves</h2>
<p>Your program needs a device, and the device is not here. In Community you can echo bytes, send a line at a set rate, or answer from a short rule file. That is enough for a first test. It is not enough for a program that must cope with a device that changes state, answers late or loses a reply.</p>
<p>Advanced fixture is a mock device that you describe once. Add the tile <strong>Advanced fixture</strong> from the Advanced toolbox. Studio makes a mock port and puts the fixture at it. It starts at once, with the preset <strong>Echo with a delay</strong>.</p>
<p>The Studio window cannot choose another preset or a scenario file yet. <span class="vss-chip vss-chip--plan">Planned</span> Until then, the choice is kept in the settings of the plugin instance, in a settings file of Studio. Ask us for the steps.</p>
<ul class="vss-ticks">
<li>It answers by rule, with states, variables and timing.</li>
<li>It sends a heartbeat, a telemetry frame or a timeline on a schedule.</li>
<li>It damages, delays or drops a reply when you tell it to.</li>
<li>It checks what your program sends, and keeps a transcript and a result.</li>
</ul>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-fixture-conversation-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-fixture-conversation-light.png" width="1280" height="800" alt="The Studio window at the Advanced level. The canvas joins the node dmm, Fixture (mock), to the node ttyVSS0, a port at /dev/pts/3, with a line marked two-way. The Monitor, filtered to dmm, shows six rows. AT+CSQ gets a reply that ends in OK. ATD5551234 gets CONNECT 9600 about 1.25 seconds later, and +++ gets OK 1 second later."></picture><figcaption>The preset AT modem. This is a pre-release build of the plugin, so the status bar reads Community. Studio had no Pro licence file.</figcaption></figure>
</div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-intro">
<h2>What Community does, and what this adds</h2>
<p>Community answers requests with <code>vss_cli respond</code> and with the Mock fixture. This plugin does the same jobs, and the ones that those cannot do.</p>
</div>
<div class="vss-table"><table>
<thead><tr><th scope="col">The job</th><th scope="col">Community</th><th scope="col">Advanced fixture</th></tr></thead>
<tbody>
<tr><th scope="row">Answer a request</th><td>Match some bytes. Send some bytes.</td><td>Match a pattern with captured values, such as <code>RD {n:int(0,15)}</code>. Build the reply from variables and expressions.</td></tr>
<tr><th scope="row">Remember what happened</th><td>No state.</td><td>States and variables. A reply can depend on what came before.</td></tr>
<tr><th scope="row">Delay a reply</th><td>A delay and a jitter.</td><td>A fixed time, a uniform, normal or exponential spread, or a table of times. It can send a reply in pieces, with a gap between them.</td></tr>
<tr><th scope="row">Send on its own</th><td>A text line or a fixed pattern, at a set rate.</td><td>Output on a period, with jitter, or at set times on a timeline. It can count the time from a state.</td></tr>
<tr><th scope="row">Damage a reply</th><td>Not possible.</td><td>Drop it, corrupt a byte, cut it short or send it twice. Each has a chance that you set.</td></tr>
<tr><th scope="row">Raise a fault</th><td>You press <strong>Inject</strong> in the Inspector. A script or a test cannot.</td><td>A scenario raises a parity, framing, overrun, break, hang-up or disconnect fault, and sends a serial break, at the time that you write. It sets DTR and RTS, and reacts when your program raises or drops them.</td></tr>
<tr><th scope="row">Check your program</th><td>Read the Monitor.</td><td>Rules say what the program must send and when. Each check passes or fails, and the results are written as JSON and as JUnit XML.</td></tr>
<tr><th scope="row">Get the same run twice</th><td>Not applicable.</td><td>Every random value comes from a seed. The same scenario, seed and input give the same output on every system.</td></tr>
</tbody></table></div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-intro">
<h2>Seven presets</h2>
<p>A preset is an ordinary scenario. Start from one, read how it works, and change it with <code>extends</code>.</p>
</div>
<div class="vss-table"><table>
<thead><tr><th scope="col">Preset</th><th scope="col">What it does</th></tr></thead>
<tbody>
<tr><th scope="row">Echo with a delay</th><td>Echoes every byte after about 5 ms, give or take 1 ms. This is the default.</td></tr>
<tr><th scope="row">AT modem</th><td>Answers <code>AT</code>, <code>ATZ</code>, <code>ATI</code>, <code>AT+CSQ</code>, <code>ATD</code>, <code>+++</code> and <code>ATH</code>. A call connects after 0.8 to 2.5 seconds, then echoes data. Send <code>+++</code> to return to command mode. The carrier drops after 30 seconds of silence. Any other command gets <code>ERROR</code>.</td></tr>
<tr><th scope="row">SCPI instrument</th><td>Answers <code>*IDN?</code>, <code>*RST</code> (busy for 300 ms), <code>*OPC?</code>, <code>MEAS:TEMP?</code>, <code>MEAS:VOLT?</code> and <code>SOUR:VOLT</code>. It has an error queue for <code>SYST:ERR?</code>.</td></tr>
<tr><th scope="row">Modbus RTU slave</th><td>Unit 1, with 16 holding registers. It reads (functions 3 and 4), writes one register (6) and writes many (16). It sends exception replies, finds frames by CRC, and replies about 2.5 ms later.</td></tr>
<tr><th scope="row">NMEA talker</th><td>Sends <code>GPGLL</code> and <code>GPVTG</code> every second, with a moving position and a correct check value.</td></tr>
<tr><th scope="row">Flaky device</th><td>Answers each line late by a random time. Sometimes it loses the answer, damages it, cuts it short or sends it twice.</td></tr>
<tr><th scope="row">Heartbeat sender</th><td>Sends <code>$HB,&lt;n&gt;*&lt;check&gt;</code> every second until your program sends <code>ACK</code>. <code>RESET</code> starts it again.</td></tr>
</tbody></table></div>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-row">
<div>
<h2>Write the behaviour once</h2>
<p>A scenario is one JSON file of up to 256 KiB. It lists the states, the rules for what your program sends, the output on a schedule, the rules for the control lines, and the checks.</p>
<p>The plugin reads the whole file when the fixture starts, so a mistake shows at the start and not in the middle of a run. An unknown key is an error. An error names the place, for example <code>on[2].do[0].after: must be a time such as 250us, 3ms or 1.5s</code>.</p>
<p>The setting <strong>Reload the scenario file when it changes</strong> makes the plugin read the file again when it changes. A file that does not read keeps the old scenario running, and the status says why.</p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-fixture-bench-monitor-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-fixture-bench-monitor-light.png" width="1280" height="800" alt="The Monitor of the Studio window, filtered to dmm, shows a bench run. HELLO unit-7 gets READY unit-7, CFG 115 gets OK, and START gets RUNNING. The last row, ERROR 7, has no reply."></picture><figcaption>The scenario below, played by a test program. The row ERROR 7 has no reply, because no rule takes it.</figcaption></figure>
</div>
<p>This scenario plays a device. The device waits for a firmware to start. It answers <code>HELLO</code>, <code>CFG</code> and <code>START</code>, and it checks five things about the program.</p>
<pre class="vss-code"><code>{
  "scenario_format": 1,
  "name": "Firmware handshake bench",
  "input": { "framing": "delimiter", "delimiter": "\n", "max_length": 128 },
  "states": ["waiting", "configured", "running"],
  "on": [
    { "name": "hello",
      "when": { "message": "HELLO {id:text}" },
      "do": [ { "send": "READY {id}\n", "after": "4ms" } ] },
    { "name": "configure",
      "when": { "message": "CFG {rate:int(1,1000)}", "state": "waiting" },
      "do": [ { "state": "configured" }, { "send": "OK\n", "after": "2ms" } ] },
    { "name": "start",
      "when": { "message": "START", "state": "configured" },
      "do": [ { "state": "running" }, { "send": "RUNNING\n", "after": "2ms" } ] }
  ],
  "expect": [
    { "name": "program says HELLO within 2 s", "message": "HELLO {*}", "within": "2s" },
    { "name": "program configures the rate", "message": "CFG {*}", "within": "4s", "after": "rule:hello" },
    { "name": "program starts the run", "message": "START", "within": "6s" },
    { "name": "no error report", "never": "ERROR{*}" },
    { "name": "program stops cleanly", "message": "STOP", "within": "8s" }
  ]
}</code></pre>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<div class="vss-row vss-row--flip">
<div>
<h2>Use it as a test bench</h2>
<p>The checks in a scenario are about what your program sends. A check can say that a message must arrive within a time, a number of times, or must never arrive.</p>
<p>The status line of the fixture says how the run goes. For a bench it reads like <strong>Bench: 3 of 5 checks passed, 2 failed</strong>. Before the run starts it reads <strong>Bench: 0 of 5 checks passed</strong>. A failure says what the fixture saw last.</p>
<ul class="vss-ticks">
<li>A transcript, <code>transcript.jsonl</code>, holds each message in and out, with times and hex, and each state and event.</li>
<li><code>results.json</code> and <code>results.xml</code> hold the results. The XML is JUnit, so a CI system can read it.</li>
<li>The plugin keeps the latest ten runs. The support bundle section <strong>Advanced fixture results</strong> holds a copy of the latest run.</li>
</ul>
<p>A command line to start a run, stop it and read it is not built yet. A run starts in Studio. <span class="vss-chip vss-chip--plan">Planned</span></p>
</div>
<figure class="vss-shot"><picture><source srcset="../../images/site/pro-fixture-bench-dark.png" media="(prefers-color-scheme: dark)"><img src="../../images/site/pro-fixture-bench-light.png" width="1280" height="800" alt="The Plugins window over the Studio window. The list has one plugin, Advanced fixture, which is Unsigned, version 1.0.0 and On. The detail shows the status Bench: 3 of 5 checks passed, 2 failed, and the permissions that the plugin asks for."></picture><figcaption>The status line of a bench run. This is a pre-release build of the plugin, so Studio shows it as Unsigned. A released plugin shows Official.</figcaption></figure>
</div>
<p>The run in the picture wrote this result. The check <code>no error report</code> failed, because the program sent <code>ERROR 7</code>. The check <code>program stops cleanly</code> failed, because the program never sent <code>STOP</code>.</p>
<pre class="vss-code"><code>&lt;?xml version="1.0" encoding="UTF-8"?&gt;
&lt;testsuites&gt;
  &lt;testsuite name="Firmware handshake bench" tests="5" failures="2" skipped="0" time="8.000000491"&gt;
    &lt;testcase classname="advanced-fixture.expect" name="program says HELLO within 2 s" time="0"/&gt;
    &lt;testcase classname="advanced-fixture.expect" name="program configures the rate" time="0"/&gt;
    &lt;testcase classname="advanced-fixture.expect" name="program starts the run" time="0"/&gt;
    &lt;testcase classname="advanced-fixture.never" name="no error report" time="0"&gt;
      &lt;failure message="seen after 3.03 s: &amp;quot;ERROR 7&amp;quot;"/&gt;
    &lt;/testcase&gt;
    &lt;testcase classname="advanced-fixture.expect" name="program stops cleanly" time="0"&gt;
      &lt;failure message="not seen within 8 s; the last message was &amp;quot;ERROR 7&amp;quot;"/&gt;
    &lt;/testcase&gt;
  &lt;/testsuite&gt;
&lt;/testsuites&gt;</code></pre>
</div></section>

<section class="icl-section icl-section--tint"><div class="icl-wrap">
<div class="vss-two">
<div>
<h2>How exact is the timing</h2>
<p>The engine of Studio writes each reply at the time that you set, so the delay is the engine's and not the plugin's. What is not exact is the start. Studio gathers what arrives for up to 1 ms before it tells the plugin.</p>
<p>A reply that is measured from the end of a request is right to about 2 ms on a quiet computer. A turn-around shorter than that is not exact. Work that is on a schedule is prepared 5 ms early, so the wake-up of the plugin does not show.</p>
<p>The <strong>Time</strong> column of the Monitor shows when Studio collected a row. It cannot show a delay of a few milliseconds.</p>
</div>
<div>
<h2>You stay in charge</h2>
<p>The plugin asks to read your ports, to send on them, to read your licence file and to keep its results in its own folder. It asks for <strong>faults</strong> only if a scenario sets the control lines, raises a fault or sends a break. It asks to read files only for the scenario file that you choose.</p>
<p>Studio lets a plugin make 100 fixture actions a second. The plugin keeps to 90, shared by all its fixtures, and the status says when output is limited.</p>
</div>
</div>
</div></section>

<section class="icl-section"><div class="icl-wrap">
<h2>What it does not do yet</h2>
<ul class="vss-ticks">
<li>It is not in a Pro release yet. It will be in the next Pro beta. It needs Studio v1.0.0-beta.8 or later, and a Pro licence.</li>
<li>Studio offers it in the window. The command line does not offer fixtures yet.</li>
<li>The window cannot choose a preset or a scenario file yet. <span class="vss-chip vss-chip--plan">Planned</span></li>
<li>On a Linux or macOS virtual port, a break and the modem lines do not reach your program. The log says so. <a href="../../guide/virtual-ports-on-linux-and-macos/">Virtual ports on Linux and macOS</a></li>
<li>A periodic send faster than about 90 a second cannot be done in this version.</li>
<li>The fixture is silent when the plugin stops. Studio does not keep its rules.</li>
<li>No text script language, no regular expressions, and no variables that last from one run to the next.</li>
<li>A fixture cannot use a Protocol decoding description file to answer.</li>
</ul>
<ul class="vss-links"><li><a href="../../solutions/develop-and-test-without-hardware/">Develop and test without hardware</a></li><li><a href="../../guide/adding-ports/#mock-fixture-advanced">The Mock fixture in Community</a></li><li><a href="../../guide/plugins/#plugins-in-the-rest-of-the-window">Plugins in the window</a></li></ul>
</div></section>

<section class="icl-section icl-section--tint icl-cta"><div class="icl-wrap">
<h2>Stop waiting for the hardware</h2>
<p class="icl-lead">Pro costs $49.99 USD per seat per year. A seat is two computers.</p>
<div class="icl-actions"><a class="icl-button" href="../../support/#talk-to-us">Contact sales</a><a href="../">What else Pro adds</a></div>
</div></section>
