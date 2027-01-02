# Copyright (c) 2026 Virtual Serial Studio contributors
# SPDX-License-Identifier: GPL-3.0-or-later
<#
.SYNOPSIS
  Installs, upgrades or uninstalls the Windows installer silently and checks what the machine looks like.

.DESCRIPTION
  The release workflow runs it on the hosted runner (docs/releasing.md, "The Windows installer"), and it runs by
  hand in a guest or on any machine you can install on, as an administrator. Every program it starts has a time
  limit: one that runs out is stopped, the process tree and the logs are printed, and the script fails, so a
  silent installer that waits for something nobody can answer ends in a reason and not in an hour of silence.

  Install    First install with /DRIVER=0 (Studio only), then an upgrade over it with the driver, which is the
             default. The driver state after the upgrade, which the installer records in the Apps & features
             key, must be one of:
               installed, installed-restart-needed   the helper service runs and the package is in the driver store
               not-trusted                           no service, no package, and the log says why
             Anything else fails. On a machine that trusts neither an unsigned nor a test-signed driver, which is
             a hosted runner, not-trusted is the expected result.
             After that, with the installer put back each time: an uninstall started as `Uninstall.exe /S _?=<folder>`
             must leave no PATH entry, helper service, driver package or start at sign-in entry; an uninstall started
             with /VSSUPGRADE=1 must keep the PATH entry and leave its scripts in undo-upgrade, and running
             those scripts, as the installer does when an upgrade is cancelled, must leave a clean machine.
  Uninstall  Silent uninstall, then no install folder, Apps & features entry, Start menu folder, helper service or
             driver package may remain.

  The installer logs (driver-setup.log, driver-remove.log) are printed on success and on failure.

.PARAMETER Phase
  Install or Uninstall.

.PARAMETER Installer
  The installer .exe (Install).

.PARAMETER SummaryFile
  A file to append a Markdown note to. In CI this is $env:GITHUB_STEP_SUMMARY.

.PARAMETER RequireSignedUninstaller
  The installed Uninstall.exe must carry a signature that is intact (Install). For a build that was signed.

.PARAMETER Seconds
  The limit for one run of the installer or the uninstaller. Default 600.
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory)][ValidateSet('Install', 'Uninstall')][string]$Phase,
  [string]$Installer,
  [string]$SummaryFile = '',
  [int]$Seconds = 600,
  [switch]$RequireSignedUninstaller
)

$ErrorActionPreference = 'Stop'

$folder = Join-Path $(if ($env:ProgramW6432) { $env:ProgramW6432 } else { $env:ProgramFiles }) 'Virtual Serial Studio'
# The installer is a 32-bit program, so its registry entries are in the 32-bit view.
$key = 'HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\VirtualSerialStudio'
# The plugins that come with Studio, and the selection that an upgrade keeps.
$boards = Join-Path $folder 'studio-plugins\com.virtualserialstudio.boards\plugin.json'
$pluginsKey = 'HKLM:\Software\WOW6432Node\Virtual Serial Studio\Installer'
$startMenu = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\Virtual Serial Studio'

function Get-DriverPackages {
  @(Get-WindowsDriver -Online -All | Where-Object { (Split-Path -Leaf $_.OriginalFileName) -eq 'vsscom_um.inf' })
}

function Show-State([string] $title) {
  Write-Host "::group::$title"
  Write-Host ('test signing: ' + ((& bcdedit.exe /enum '{current}' 2>&1 | Select-String -Pattern 'testsigning') -join ' '))
  $service = Get-Service -Name vsscom_helper -ErrorAction SilentlyContinue
  Write-Host ('helper service: ' + $(if ($service) { $service.Status } else { 'none' }))
  Write-Host ('vsscom_um packages in the driver store: ' + (Get-DriverPackages).Count)
  if (Test-Path -LiteralPath $key) { Get-ItemProperty -LiteralPath $key | Select-Object DisplayName, DisplayVersion, VssDriver | Format-List | Out-String | Write-Host }
  foreach ($name in 'driver-setup.log', 'driver-remove.log') {
    $log = Join-Path $folder $name
    if (Test-Path -LiteralPath $log) {
      Write-Host "--- $name"
      Get-Content -LiteralPath $log | ForEach-Object { Write-Host "  $_" }
    }
  }
  Write-Host '::endgroup::'
}

# Starts a program and waits for it for a limited time. When it runs out the process tree is printed and stopped.
function Invoke-Bounded([string] $File, [string[]] $Arguments, [string] $What) {
  Write-Host "$What ..."
  $started = Get-Date
  $process = if ($Arguments) { Start-Process -FilePath $File -ArgumentList $Arguments -PassThru } else { Start-Process -FilePath $File -PassThru }
  if (-not $process.WaitForExit($Seconds * 1000)) {
    Write-Host "::error title=$What did not finish::It was still running after $Seconds seconds and was stopped."
    Write-Host '::group::Processes'
    Get-CimInstance Win32_Process | Select-Object ProcessId, ParentProcessId, Name, CommandLine |
      Format-Table -AutoSize -Wrap | Out-String -Width 250 | Write-Host
    Write-Host '::endgroup::'
    Show-State "State after $What timed out"
    & taskkill.exe /T /F /PID $process.Id | Out-Null
    throw "$What did not finish in $Seconds seconds."
  }
  $process.WaitForExit()
  Write-Host ("$What finished in {0:N0} s with exit code {1}" -f ((Get-Date) - $started).TotalSeconds, $process.ExitCode)
  return $process.ExitCode
}

# Starts a program from the install folder that runs until it is stopped, as a Studio in the notification area
# does. Windows cannot replace or delete a program that runs, so the upgrade and the uninstall must close it. The agent
# and the control gateway run until they are stopped too.
function Start-Held([string] $before) {
  $programs = [ordered]@{ 'vss_cli.exe' = @('virtual', '--kind=loopback'); 'vss_agent.exe' = @(); 'vss_gate.exe' = @() }
  $held = @()
  foreach ($name in $programs.Keys) {
    $start = @{ FilePath = (Join-Path $folder "bin\$name"); PassThru = $true; WindowStyle = 'Hidden' }
    if ($programs[$name].Count -gt 0) { $start.ArgumentList = $programs[$name] }
    $process = Start-Process @start
    Start-Sleep -Seconds 3
    if ($process.HasExited) { throw "$name ended by itself with exit code $($process.ExitCode), so it was not running before the $before." }
    Write-Host "$name (process $($process.Id)) runs from the install folder before the $before."
    $held += $process
  }
  return $held
}

function Assert-Closed($held, [string] $after) {
  foreach ($process in $held) {
    if (-not $process.WaitForExit(30000)) {
      & taskkill.exe /F /PID $process.Id | Out-Null
      throw "The $after left a program running from the install folder (process $($process.Id))."
    }
  }
  Write-Host "The $after closed the programs that ran from the install folder."
}

function Assert-Studio([string] $when) {
  foreach ($file in 'bin\vss_gui.exe', 'bin\vss_cli.exe', 'bin\vss_agent.exe', 'bin\vss_gate.exe', 'plugins\platforms\qoffscreen.dll', 'bin\driver\setup-driver.ps1', 'bin\driver\driver\vsscom_um.cat', 'bin\driver\helper\vsscom_helper.exe', 'Uninstall.exe') {
    if (-not (Test-Path -LiteralPath (Join-Path $folder $file))) { throw "$file is missing after the $when." }
  }
  if (-not (Test-Path -Path (Join-Path $folder 'share\virtual_serial_studio\python\vss_control-*.whl'))) { throw "The wheel of the Python client is missing after the $when." }
  if (-not (Test-Path -LiteralPath $key)) { throw "No Apps & features entry after the $when." }
  if ($RequireSignedUninstaller) {
    # The installer writes this file, so only the copy on the machine shows that the signature survived.
    $signature = Get-AuthenticodeSignature -LiteralPath (Join-Path $folder 'Uninstall.exe')
    if (-not $signature.SignerCertificate -or [string]$signature.Status -in 'NotSigned', 'HashMismatch', 'Incompatible') {
      throw "Uninstall.exe is not signed, or its signature is damaged, after the $when ($($signature.Status))."
    }
    Write-Host "Uninstall.exe is signed by $($signature.SignerCertificate.Subject) ($($signature.Status))."
  }
}

try {
  if ($Phase -eq 'Install') {
    if (-not $Installer) { throw '-Installer is required to install.' }
    $path = (Resolve-Path $Installer).Path
    Show-State 'State before the install'

    # The machine PATH before anything: the installer must add one folder to it, however long it is
    # (a hosted runner's is far longer than the 1024 characters CPack's own PATH code stops at), and
    # the uninstall must give the same PATH back.
    $pathBefore = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    Write-Host "The machine PATH is $($pathBefore.Length) characters before the install."
    if ($env:RUNNER_TEMP) { Set-Content -LiteralPath (Join-Path $env:RUNNER_TEMP 'vss-path-before.txt') -Value $pathBefore -NoNewline -Encoding utf8 }

    $code = Invoke-Bounded $path @('/S', '/DRIVER=0', '/BOARDS=0', '/ADDTOPATH=1') 'First install, without the driver and the plugin, on the PATH'
    if ($code -ne 0) { throw "The installer exited with $code (first install, /DRIVER=0)." }
    Assert-Studio 'first install'
    if ((Get-ItemProperty -LiteralPath $key).VssDriver -ne 'skipped') { throw 'The driver was not recorded as skipped after /DRIVER=0.' }
    if (Get-Service -Name vsscom_helper -ErrorAction SilentlyContinue) { throw '/DRIVER=0 installed the helper service.' }
    if ((Get-DriverPackages).Count -ne 0) { throw '/DRIVER=0 installed the driver.' }
    if (Test-Path -LiteralPath (Join-Path $folder 'studio-plugins')) { throw '/BOARDS=0 installed the Boards plugin.' }

    $held = Start-Held 'upgrade'
    $code = Invoke-Bounded $path @('/S') 'Upgrade, with the driver'
    Show-State 'State after the upgrade'
    if ($code -ne 0) { throw "The installer exited with $code (upgrade)." }
    Assert-Closed $held 'upgrade'
    Assert-Studio 'upgrade'
    if (Test-Path -LiteralPath $boards) { throw 'The upgrade installed the Boards plugin, which the first install left out.' }
    $state = (Get-ItemProperty -LiteralPath $key).VssDriver
    $log = Join-Path $folder 'driver-setup.log'
    $service = Get-Service -Name vsscom_helper -ErrorAction SilentlyContinue
    switch ($state) {
      { $_ -in 'installed', 'installed-restart-needed' } {
        if (-not $service -or $service.Status -ne 'Running') { throw 'The driver is installed but the helper service is not running.' }
        if ((Get-DriverPackages).Count -ne 1) { throw 'The driver package is not in the driver store.' }
      }
      'not-trusted' {
        if ($service) { throw 'The driver was refused but a helper service exists.' }
        if ((Get-DriverPackages).Count -ne 0) { throw 'The driver was refused but a package is in the driver store.' }
        if ((Get-Content -LiteralPath $log -Raw) -notmatch 'not signed by a publisher this machine trusts') { throw 'driver-setup.log does not say why the driver was refused.' }
      }
      default { throw "Unexpected driver state '$state' after the upgrade." }
    }
    if ($SummaryFile) {
      Add-Content -LiteralPath $SummaryFile -Encoding utf8 -Value @('', '### Windows installer', '',
        "Silent install with the driver, on this runner: **$state**. A runner trusts neither an unsigned nor a test-signed driver, so ``not-trusted`` (Studio installed, driver and service not) is the expected result here; the guest tests in docs/releasing.md cover the installed driver.")
    }

    if (-not (Test-Path -LiteralPath (Join-Path $startMenu 'Virtual Serial Studio.lnk'))) { throw 'The Start menu shortcut is missing.' }
    # /ADDTOPATH=1 put the folder on the machine PATH once, left the rest as it was, and the upgrade
    # (a plain /S) did not take it away or add it again.
    $bin = Join-Path $folder 'bin'
    # Empty entries (a trailing ;) do not count: the installer drops them.
    $pathNow = @([Environment]::GetEnvironmentVariable('Path', 'Machine').Split(';') | Where-Object { $_ })
    $ours = @($pathNow | Where-Object { $_.TrimEnd([char]92) -ieq $bin })
    if ($ours.Count -ne 1) { throw "The folder $bin is on the machine PATH $($ours.Count) times after /ADDTOPATH=1 and an upgrade; it should be once." }
    $expected = (@($pathBefore.Split(';') | Where-Object { $_ }) + $bin) -join ';'
    if (($pathNow -join ';') -ne $expected) { throw 'The installer changed more of the machine PATH than its own folder.' }

    # Two uninstalls that start from the install folder, which is how a deployment tool makes an uninstall wait
    # (_?=<folder>). Only the one told it is an upgrade (/VSSUPGRADE=1, which the installer passes) may keep the
    # driver, the helper service and the PATH entry. Each is followed by a new install, so that the Uninstall
    # phase still finds an installed Studio. An uninstaller started with _?= cannot delete itself, so the folder
    # is removed here.
    $runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    $runName = 'Virtual Serial Studio'
    function Get-OurPathEntries { @([Environment]::GetEnvironmentVariable('Path', 'Machine').Split(';') | Where-Object { $_ -and $_.TrimEnd([char]92) -ieq $bin }) }
    function Add-OurRunEntry {
      if ($null -eq (Get-ItemProperty -LiteralPath $runKey -Name $runName -ErrorAction SilentlyContinue)) {
        New-ItemProperty -LiteralPath $runKey -Name $runName -Value ('"{0}" --background' -f (Join-Path $folder 'bin\vss_gui.exe')) | Out-Null
      }
    }
    $uninstaller = Join-Path $folder 'Uninstall.exe'
    $hadDriverScripts = Test-Path -LiteralPath (Join-Path $folder 'bin\driver\remove-driver.ps1')

    # (a) No switch: everything goes, wherever the uninstaller runs from.
    Add-OurRunEntry
    $code = Invoke-Bounded $uninstaller @('/S', "_?=$folder") 'Uninstall from the install folder, not an upgrade'
    Show-State 'State after the uninstall from the install folder'
    if ($code -ne 0) { throw "The uninstaller exited with $code (_?= without the upgrade switch)." }
    if (Get-Service -Name vsscom_helper -ErrorAction SilentlyContinue) { throw 'An uninstall with _?= and no upgrade switch left the helper service.' }
    if ((Get-DriverPackages).Count -ne 0) { throw 'An uninstall with _?= and no upgrade switch left the driver package.' }
    if ((Get-OurPathEntries).Count -ne 0) { throw 'An uninstall with _?= and no upgrade switch left the folder on the machine PATH.' }
    if ($null -ne (Get-ItemProperty -LiteralPath $runKey -Name $runName -ErrorAction SilentlyContinue)) { throw 'An uninstall with _?= and no upgrade switch left the start at sign-in entry.' }
    if (Test-Path -LiteralPath (Join-Path $folder 'undo-upgrade')) { throw 'An uninstall with no upgrade switch left an undo-upgrade folder.' }
    Remove-Item -LiteralPath $folder -Recurse -Force
    $code = Invoke-Bounded $path @('/S', '/ADDTOPATH=1') 'Install again'
    if ($code -ne 0) { throw "The installer exited with $code (install again after the uninstall from the install folder)." }
    if (-not (Test-Path -LiteralPath $boards)) { throw 'An install with no /BOARDS switch left the Boards plugin out.' }
    Assert-Studio 'install after the uninstall from the install folder'

    # (b) The switch: the PATH entry stays, Studio goes, and the scripts that finish the job are left.
    Add-OurRunEntry
    $code = Invoke-Bounded $uninstaller @('/S', '/VSSUPGRADE=1', "_?=$folder") 'Uninstall as an upgrade'
    Show-State 'State after the uninstall as an upgrade'
    if ($code -ne 0) { throw "The uninstaller exited with $code (upgrade switch)." }
    if (Test-Path -LiteralPath (Join-Path $folder 'bin\vss_gui.exe')) { throw 'The uninstall as an upgrade left Studio.' }
    if ((Get-OurPathEntries).Count -ne 1) { throw 'The uninstall as an upgrade did not keep the folder on the machine PATH once.' }
    if ($null -eq (Get-ItemProperty -LiteralPath $runKey -Name $runName -ErrorAction SilentlyContinue)) { throw 'The uninstall as an upgrade removed the start at sign-in entry.' }
    $stash = Join-Path $folder 'undo-upgrade'
    $stashed = @('edit-path.ps1', 'stop-studio.ps1')
    if ($hadDriverScripts) { $stashed += @('remove-driver.ps1', 'helper\install-helper.ps1') }
    foreach ($name in $stashed) {
      if (-not (Test-Path -LiteralPath (Join-Path $stash $name))) { throw "The uninstall as an upgrade did not leave undo-upgrade\$name." }
    }
    # What the installer does when the upgrade is cancelled: run those scripts from the stash.
    $powershell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $undo = [ordered]@{
      'remove-driver.ps1' = @()
      'edit-path.ps1'     = @('-Action', 'Remove', '-Directory', $bin)
      'stop-studio.ps1'   = @('-Action', 'Forget', '-Directory', $bin)
    }
    foreach ($name in $undo.Keys) {
      $script = Join-Path $stash $name
      if (-not (Test-Path -LiteralPath $script)) { continue }
      $extra = @($undo[$name])
      $out = & $powershell -NoProfile -ExecutionPolicy Bypass -File $script @extra 2>&1
      $out | ForEach-Object { Write-Host "  $_" }
      if ($LASTEXITCODE -notin 0, 10) { throw "undo-upgrade\$name exited with $LASTEXITCODE." }
    }
    if (Get-Service -Name vsscom_helper -ErrorAction SilentlyContinue) { throw 'The clean-up of an upgrade left the helper service.' }
    if ((Get-DriverPackages).Count -ne 0) { throw 'The clean-up of an upgrade left the driver package.' }
    if ((Get-OurPathEntries).Count -ne 0) { throw 'The clean-up of an upgrade left the folder on the machine PATH.' }
    if ($null -ne (Get-ItemProperty -LiteralPath $runKey -Name $runName -ErrorAction SilentlyContinue)) { throw 'The clean-up of an upgrade left the start at sign-in entry.' }
    Remove-Item -LiteralPath $folder -Recurse -Force
    $code = Invoke-Bounded $path @('/S', '/ADDTOPATH=1') 'Install again'
    if ($code -ne 0) { throw "The installer exited with $code (install again after the uninstall as an upgrade)." }
    Assert-Studio 'install after the uninstall as an upgrade'
    if ((Get-OurPathEntries).Count -ne 1) { throw 'The folder is not on the machine PATH exactly once after installing again.' }
    if (Test-Path -LiteralPath $stash) { throw 'A finished install left undo-upgrade.' }
  }
  else {
    Show-State 'State before the uninstall'

    # What a Studio that ran leaves with its user: the start at sign-in entry, a running setup that says ports
    # run, and the program itself. The uninstall must remove the first, note in the second that the ports were
    # stopped, and close the third. An entry or a file that is there already is somebody's own and is not replaced.
    $runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    $runName = 'Virtual Serial Studio'
    if ($null -eq (Get-ItemProperty -LiteralPath $runKey -Name $runName -ErrorAction SilentlyContinue)) {
      New-ItemProperty -LiteralPath $runKey -Name $runName -Value ('"{0}" --background' -f (Join-Path $folder 'bin\vss_gui.exe')) | Out-Null
    }
    $data = Join-Path $env:APPDATA 'iainchesworthlabs\Virtual Serial Studio'
    $running = Join-Path $data 'running-setup.json'
    $madeRunning = -not (Test-Path -LiteralPath $running)
    if ($madeRunning) {
      New-Item -ItemType Directory -Force -Path $data | Out-Null
      Set-Content -LiteralPath $running -NoNewline -Encoding ascii -Value '{"dirty":false,"documentPath":"","setup":{"links":[],"ports":[{"kind":"virtual","name":"check","virtual_kind":"loopback"}],"version":1},"stopped":false,"version":1}'
    }
    $held = Start-Held 'uninstall'

    # The uninstaller copies itself to a temporary folder and returns at once, so wait for the folder to go.
    $code = Invoke-Bounded (Join-Path $folder 'Uninstall.exe') @('/S') 'Uninstall'
    if ($code -ne 0) { throw "The uninstaller exited with $code." }
    Assert-Closed $held 'uninstall'
    $deadline = (Get-Date).AddSeconds($Seconds)
    while ((Test-Path -LiteralPath $folder) -and (Get-Date) -lt $deadline) { Start-Sleep -Seconds 2 }
    if (Test-Path -LiteralPath $folder) {
      Get-ChildItem -LiteralPath $folder -Recurse | Select-Object -First 20 FullName | Out-String | Write-Host
      throw "$folder is still there after the uninstall."
    }
    if (Test-Path -LiteralPath $key) { throw 'The Apps & features entry is still there.' }
    if (Test-Path -LiteralPath $pluginsKey) { throw 'The selection of plugins is still in the registry.' }
    if (Get-Service -Name vsscom_helper -ErrorAction SilentlyContinue) { throw 'The helper service is still there.' }
    if ((Get-DriverPackages).Count -ne 0) { throw 'The driver package is still in the driver store.' }
    if (Test-Path -LiteralPath $startMenu) { throw 'The Start menu folder is still there.' }
    if ($null -ne (Get-ItemProperty -LiteralPath $runKey -Name $runName -ErrorAction SilentlyContinue)) { throw 'The start at sign-in entry is still there.' }
    if ($madeRunning) {
      $text = Get-Content -LiteralPath $running -Raw
      Remove-Item -LiteralPath $running -Force
      if ($text -notmatch '"stopped"\s*:\s*true') { throw "The running setup does not say that the ports were stopped: $text" }
      if ($text -notmatch '"name":"check"') { throw "The uninstall changed more of the running setup than the stopped mark: $text" }
    }
    $pathNow = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    if ($pathNow -like '*Virtual Serial Studio*') { throw 'The folder is still on the machine PATH.' }
    $before = if ($env:RUNNER_TEMP) { Join-Path $env:RUNNER_TEMP 'vss-path-before.txt' } else { '' }
    if ($before -and (Test-Path -LiteralPath $before)) {
      # The PATH is what it was, apart from empty entries.
      $was = (Get-Content -LiteralPath $before -Raw).Split(';') | Where-Object { $_ }
      if ((($pathNow.Split(';') | Where-Object { $_ }) -join ';') -ne ($was -join ';')) { throw 'The machine PATH is not what it was before the install.' }
    }
    Write-Host 'The uninstall left nothing behind.'
  }
}
catch {
  Show-State "State after the failure: $($_.Exception.Message)"
  throw
}
