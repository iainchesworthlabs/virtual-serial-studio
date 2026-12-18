#!/usr/bin/env pwsh
#
# Copyright (c) 2026 Virtual Serial Studio contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
<#
.SYNOPSIS
    Runs the release acceptance steps that need a clean Windows: Studio's installer, the Pro
    plugins' installer and the licence, as a customer meets them. tools/vm/guest-cell.ps1 copies
    this file and the installers in and runs it; run it by hand only to repeat a run, and only in
    a disposable guest, because it installs and removes programs for everyone on the computer.

.DESCRIPTION
    The files are in C:\vss (or -Root):

      studio-setup.exe            the Studio installer (required)
      check-windows-installer.ps1 tools/ci/check-windows-installer.ps1 (required)
      pro-setup.exe               the Pro plugins installer (optional)
      licences\good.vsslic        a licence for every Pro plugin (optional, with the others)
      licences\single.vsslic      a licence for one Pro plugin
      licences\expired.vsslic     a licence that has ended
      licences\revoked.vsslic     a licence on the revocation list built into the release (optional)

    A licence names the computers it is for, so issue the test licences for the guest's computer
    name, or as a site licence. They are signed with the owner's key: the shipped plugins refuse
    a licence signed with a test key, on purpose.

    The steps, with the case of the end-to-end test run that each one stands in for:

      S1  install, upgrade, uninstall and install again, silently (A1, A7):
          tools/ci/check-windows-installer.ps1 -Phase Install, the check the release workflow runs
      S2  vss_cli --version, selftest and loopback run from the install folder (A1, A6)
      S3  vss_cli licence says Community before a licence (B2)
      P1  the Pro installer, silently: four plugin folders and one Apps & features entry (B2)
      P2  vss_cli plugin list --json: four signed plugins, none covered by a licence (B2)
      L1  a tampered licence is not imported (B2)
      L2  an expired licence covers no plugin (B2, B7)
      L3  a single-plugin licence covers exactly one plugin (B2)
      L4  a revoked licence is not imported (B2)
      L5  the full licence covers all four plugins, and importing it again copies nothing (B2)
      P3  the Pro uninstaller removes the plugin folders and its entry (B7)
      S4  Studio's silent uninstall leaves nothing behind (A7):
          tools/ci/check-windows-installer.ps1 -Phase Uninstall

    Each step is pass, fail, skip (with the reason) or not_run. The result is
    C:\vss\acceptance-out\result-acceptance.json, beside a log for each step, zipped into
    C:\vss\acceptance-out.zip. The exit code is 0; the result file says what happened.
#>

param(
    [string] $Root = 'C:\vss',
    [int] $Seconds = 600
)

$ErrorActionPreference = 'Stop'
$out = Join-Path $Root 'acceptance-out'
Remove-Item -LiteralPath $out -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $out | Out-Null

$results = [System.Collections.Generic.List[object]]::new()
function Add-Result([string] $Id, [string] $Status, [string] $Detail) {
    $results.Add([pscustomobject]@{ id = $Id; status = $Status; detail = $Detail })
    Write-Host ('{0,-3} {1,-8} {2}' -f $Id, $Status, $Detail)
}

# Runs a program to its end with a time limit and returns its exit code and what it printed.
# Standard output and standard error are kept apart, as a script that reads them would.
function Invoke-Program([string] $File, [string[]] $Arguments, [string] $Log) {
    $stdout = "$Log.out"
    $stderr = "$Log.err"
    $process = Start-Process -FilePath $File -ArgumentList $Arguments -PassThru -NoNewWindow `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr
    if (-not $process.WaitForExit($Seconds * 1000)) {
        & taskkill.exe /T /F /PID $process.Id | Out-Null
        return [pscustomobject]@{ Code = $null; Out = (Get-Content -LiteralPath $stdout -Raw); Err = "stopped after $Seconds seconds" }
    }
    $process.WaitForExit()
    return [pscustomobject]@{
        Code = $process.ExitCode
        Out  = [string](Get-Content -LiteralPath $stdout -Raw -ErrorAction SilentlyContinue)
        Err  = [string](Get-Content -LiteralPath $stderr -Raw -ErrorAction SilentlyContinue)
    }
}

# Runs one step. The body returns the detail of a pass, or throws with the reason of a failure.
function Invoke-Step([string] $Id, [scriptblock] $Body) {
    try {
        $detail = & $Body
        Add-Result $Id 'pass' ([string]$detail)
        return $true
    } catch {
        Add-Result $Id 'fail' $_.Exception.Message
        return $false
    }
}

$folder = Join-Path $(if ($env:ProgramW6432) { $env:ProgramW6432 } else { $env:ProgramFiles }) 'Virtual Serial Studio'
$cli = Join-Path $folder 'bin\vss_cli.exe'
$studioSetup = Join-Path $Root 'studio-setup.exe'
$proSetup = Join-Path $Root 'pro-setup.exe'
$checker = Join-Path $Root 'check-windows-installer.ps1'
$licences = Join-Path $Root 'licences'
$pluginsRoot = Join-Path $env:ProgramData 'Virtual Serial Studio\plugins'
# The installer check runs under PowerShell 7 in the release workflow; use it when the guest has it.
$pwsh = if (Get-Command pwsh -ErrorAction SilentlyContinue) { (Get-Command pwsh).Source } else { (Get-Process -Id $PID).Path }
# The Pro installer is a 32-bit NSIS program; its entry may be in either view of the registry.
$proKeys = @(
    'HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\VSSPluginBundle',
    'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\VSSPluginBundle'
)

function Get-ProKey { $proKeys | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1 }

function Invoke-Cli([string[]] $Arguments, [string] $Name) {
    return Invoke-Program $cli $Arguments (Join-Path $out $Name)
}

# The Pro plugins as `vss_cli plugin list --json` sees them.
function Get-ProPlugins([string] $Name) {
    $r = Invoke-Cli @('plugin', 'list', '--json') $Name
    if ($r.Code -ne 0) { throw "vss_cli plugin list --json exited with $($r.Code): $($r.Err)" }
    $list = $r.Out | ConvertFrom-Json
    return @($list.plugins | Where-Object { $_.id -like 'com.virtualserialstudio.*' })
}

# How many Pro plugins the licence covers, or $null when this vss_cli reads no licence.
function Get-CoveredCount([string] $Name) {
    $plugins = Get-ProPlugins $Name
    if (@($plugins | Where-Object { -not $_.licence.checked }).Count -gt 0) { return $null }
    return @($plugins | Where-Object { $_.licence.covered }).Count
}

function Import-Licence([string] $File, [string] $Name) {
    return Invoke-Cli @('licence', 'import', $File) $Name
}

# --- Studio -----------------------------------------------------------------------------------

$installed = $false
if (-not (Test-Path -LiteralPath $studioSetup) -or -not (Test-Path -LiteralPath $checker)) {
    Add-Result 'S1' 'not_run' 'studio-setup.exe or check-windows-installer.ps1 is not in the folder'
} else {
    $installed = Invoke-Step 'S1' {
        & $pwsh -NoProfile -File $checker -Phase Install -Installer $studioSetup -Seconds $Seconds *> (Join-Path $out 's1.log')
        if ($LASTEXITCODE -ne 0) { throw "check-windows-installer.ps1 -Phase Install exited with $LASTEXITCODE; see s1.log" }
        'installed, upgraded with the driver, uninstalled two ways and installed again, silently'
    }
}

if (-not $installed) {
    foreach ($id in 'S2', 'S3', 'P1', 'P2', 'L1', 'L2', 'L3', 'L4', 'L5', 'P3', 'S4') { Add-Result $id 'not_run' 'Studio is not installed' }
} else {
    Invoke-Step 'S2' {
        $version = Invoke-Cli @('--version') 's2-version'
        if ($version.Code -ne 0) { throw "vss_cli --version exited with $($version.Code)" }
        $selftest = Invoke-Cli @('selftest') 's2-selftest'
        if ($selftest.Code -ne 0 -or $selftest.Out -notmatch 'selftest ok') { throw "vss_cli selftest exited with $($selftest.Code)" }
        $loopback = Invoke-Cli @('loopback', '--seconds=2') 's2-loopback'
        if ($loopback.Code -ne 0) { throw "vss_cli loopback --seconds=2 exited with $($loopback.Code): $($loopback.Err)" }
        "$($version.Out.Trim()); selftest ok; loopback ran for 2 s"
    } | Out-Null

    Invoke-Step 'S3' {
        $r = Invoke-Cli @('licence') 's3-licence'
        if ($r.Code -ne 0) { throw "vss_cli licence exited with $($r.Code)" }
        if ($r.Out -notmatch '(?m)^Edition: community') { throw "the edition before a licence is not community: $($r.Out)" }
        'Edition: community'
    } | Out-Null

    # --- Pro --------------------------------------------------------------------------------------

    $proInstalled = $false
    if (-not (Test-Path -LiteralPath $proSetup)) {
        foreach ($id in 'P1', 'P2', 'L1', 'L2', 'L3', 'L4', 'L5', 'P3') { Add-Result $id 'skip' 'no pro-setup.exe was given' }
    } else {
        $proInstalled = Invoke-Step 'P1' {
            $r = Invoke-Program $proSetup @('/S') (Join-Path $out 'p1-install')
            if ($r.Code -ne 0) { throw "the Pro installer exited with $($r.Code)" }
            $folders = @(Get-ChildItem -LiteralPath $pluginsRoot -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -like 'com.virtualserialstudio.*' })
            if ($folders.Count -ne 4) { throw "$($folders.Count) Pro plugin folders in $pluginsRoot, not 4" }
            $key = Get-ProKey
            if (-not $key) { throw 'the Pro installer made no Apps & features entry' }
            $name = (Get-ItemProperty -LiteralPath $key).DisplayName
            if ($name -notlike 'Virtual Serial Studio Pro plugins*') { throw "the Apps & features entry is named '$name'" }
            "four plugin folders; Apps & features: $name"
        }

        if (-not $proInstalled) {
            foreach ($id in 'P2', 'L1', 'L2', 'L3', 'L4', 'L5', 'P3') { Add-Result $id 'not_run' 'the Pro plugins are not installed' }
        } else {
            $readsLicence = $true
            Invoke-Step 'P2' {
                $plugins = Get-ProPlugins 'p2-list'
                if ($plugins.Count -ne 4) { throw "plugin list shows $($plugins.Count) Pro plugins, not 4" }
                $unsigned = @($plugins | Where-Object { $_.signature -ne 'present' -or $_.state -ne 'found' })
                if ($unsigned.Count -gt 0) { throw "not signed or not in order: $(($unsigned | ForEach-Object { $_.id }) -join ', ')" }
                $covered = Get-CoveredCount 'p2-covered'
                if ($null -eq $covered) {
                    $script:readsLicence = $false
                    return 'four signed plugins; this vss_cli does not read the licence, so the licence steps cannot see coverage'
                }
                if ($covered -ne 0) { throw "$covered plugins are covered before any licence" }
                'four signed plugins, none covered by a licence'
            } | Out-Null

            $files = @{}
            foreach ($name in 'good', 'single', 'expired', 'revoked') {
                $path = Join-Path $licences "$name.vsslic"
                if (Test-Path -LiteralPath $path) { $files[$name] = $path }
            }
            $noCoverage = 'this vss_cli does not read the licence in plugin list'

            if (-not $files.ContainsKey('good')) {
                Add-Result 'L1' 'skip' 'no licences\good.vsslic to tamper with'
            } else {
                Invoke-Step 'L1' {
                    $bytes = [System.IO.File]::ReadAllBytes($files['good'])
                    # Change one byte in the middle of the file: the signature no longer holds.
                    $middle = [int]($bytes.Length / 2)
                    $bytes[$middle] = $bytes[$middle] -bxor 0x01
                    $tampered = Join-Path $out 'tampered.vsslic'
                    [System.IO.File]::WriteAllBytes($tampered, $bytes)
                    $r = Import-Licence $tampered 'l1-import'
                    if ($r.Code -ne 1) { throw "importing a tampered licence exited with $($r.Code), not 1: $($r.Out)$($r.Err)" }
                    if ($r.Err -notmatch '^Not imported') { throw "the refusal does not start 'Not imported': $($r.Err)" }
                    $r.Err.Trim()
                } | Out-Null
            }

            if (-not $files.ContainsKey('expired')) {
                Add-Result 'L2' 'skip' 'no licences\expired.vsslic'
            } else {
                Invoke-Step 'L2' {
                    $r = Import-Licence $files['expired'] 'l2-import'
                    if (-not $readsLicence) { return "import exited with $($r.Code); $noCoverage" }
                    $covered = Get-CoveredCount 'l2-covered'
                    if ($covered -ne 0) { throw "an expired licence covers $covered plugins" }
                    "import exited with $($r.Code); no plugin covered"
                } | Out-Null
            }

            if (-not $files.ContainsKey('single')) {
                Add-Result 'L3' 'skip' 'no licences\single.vsslic'
            } elseif (-not $readsLicence) {
                Add-Result 'L3' 'skip' $noCoverage
            } else {
                Invoke-Step 'L3' {
                    $r = Import-Licence $files['single'] 'l3-import'
                    if ($r.Code -ne 0) { throw "importing the single-plugin licence exited with $($r.Code): $($r.Err)" }
                    $covered = Get-CoveredCount 'l3-covered'
                    if ($covered -ne 1) { throw "a single-plugin licence covers $covered plugins, not 1" }
                    'exactly one plugin covered'
                } | Out-Null
            }

            if (-not $files.ContainsKey('revoked')) {
                Add-Result 'L4' 'skip' 'no licences\revoked.vsslic'
            } else {
                Invoke-Step 'L4' {
                    $r = Import-Licence $files['revoked'] 'l4-import'
                    if ($r.Code -ne 1) { throw "importing a revoked licence exited with $($r.Code), not 1: $($r.Out)" }
                    $r.Err.Trim()
                } | Out-Null
            }

            if (-not $files.ContainsKey('good')) {
                Add-Result 'L5' 'skip' 'no licences\good.vsslic'
            } else {
                Invoke-Step 'L5' {
                    $r = Import-Licence $files['good'] 'l5-import'
                    if ($r.Code -ne 0) { throw "importing the licence exited with $($r.Code): $($r.Err)" }
                    $again = Import-Licence $files['good'] 'l5-again'
                    if ($again.Code -ne 0 -or $again.Out -notmatch 'installed already') { throw "importing it again did not say it is installed already: $($again.Out)$($again.Err)" }
                    $edition = Invoke-Cli @('licence') 'l5-licence'
                    if ($edition.Out -notmatch '(?m)^Edition: pro') { throw "the edition after the import is not pro: $($edition.Out)" }
                    if (-not $readsLicence) { return "imported; Edition: pro; $noCoverage" }
                    $covered = Get-CoveredCount 'l5-covered'
                    if ($covered -ne 4) { throw "the licence covers $covered plugins, not 4" }
                    'imported once; Edition: pro; all four plugins covered'
                } | Out-Null
            }

            Invoke-Step 'P3' {
                $key = Get-ProKey
                if (-not $key) { throw 'the Pro Apps & features entry is gone before the uninstall' }
                $quiet = (Get-ItemProperty -LiteralPath $key).QuietUninstallString
                if (-not $quiet -or $quiet -notmatch '^"([^"]+)"\s*(.*)$') { throw "the entry has no usable QuietUninstallString: $quiet" }
                $uninstaller = $Matches[1]
                # _?= makes the NSIS uninstaller run in place, so this waits for the real work.
                $r = Invoke-Program $uninstaller @('/S', "_?=$(Split-Path -Parent $uninstaller)") (Join-Path $out 'p3-uninstall')
                if ($r.Code -ne 0) { throw "the Pro uninstaller exited with $($r.Code)" }
                $left = @(Get-ChildItem -LiteralPath $pluginsRoot -Directory -ErrorAction SilentlyContinue |
                    Where-Object { $_.Name -like 'com.virtualserialstudio.*' })
                if ($left.Count -gt 0) { throw "plugin folders left: $(($left | ForEach-Object { $_.Name }) -join ', ')" }
                if (Get-ProKey) { throw 'the Apps & features entry is still there' }
                'the plugin folders and the entry are gone'
            } | Out-Null
        }
    }

    if (Test-Path -LiteralPath $checker) {
        Invoke-Step 'S4' {
            & $pwsh -NoProfile -File $checker -Phase Uninstall -Seconds $Seconds *> (Join-Path $out 's4.log')
            if ($LASTEXITCODE -ne 0) { throw "check-windows-installer.ps1 -Phase Uninstall exited with $LASTEXITCODE; see s4.log" }
            'nothing left behind'
        } | Out-Null
    }
}

$document = [pscustomobject]@{
    schema   = 1
    computer = $env:COMPUTERNAME
    finished = (Get-Date).ToUniversalTime().ToString('o')
    results  = $results
}
$document | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $out 'result-acceptance.json') -Encoding utf8
Compress-Archive -Path $out -DestinationPath "$out.zip" -Force
exit 0
