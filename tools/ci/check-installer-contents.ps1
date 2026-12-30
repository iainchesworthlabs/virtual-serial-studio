# Copyright (c) 2026 Virtual Serial Studio contributors
# SPDX-License-Identifier: GPL-3.0-or-later
<#
.SYNOPSIS
  Checks that every program and library inside the Windows installer is signed.

.DESCRIPTION
  Unpacks the installer with 7-Zip, without running it, and gives every .exe, .dll and .cat in it to
  verify-windows-signatures.ps1. That covers Studio, the driver, the Qt and Microsoft files, the helper DLLs
  that NSIS runs while the installer is open, and the uninstaller, so a new file that nobody signs fails the
  release instead of reaching a user.

  7-Zip lists the uninstaller only when a finished one was packed (cmake/packaging/windows/nsis-signing.cmake),
  so its absence means that it was left unsigned, and that fails too.

.PARAMETER Mode
  test or production, as SIGN_WINDOWS says. In mode false nothing is signed, so do not call it.

.PARAMETER SkipTimestamp
  Accept a signature without a timestamp. Only for the rehearsal, which signs with a throwaway certificate.
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory)][string]$Installer,
  [Parameter(Mandatory)][ValidateSet('test', 'production')][string]$Mode,
  [string]$SummaryFile = '',
  [switch]$SkipTimestamp
)

$ErrorActionPreference = 'Stop'

$sevenZip = Get-Command 7z -ErrorAction SilentlyContinue
$sevenZip = if ($sevenZip) { $sevenZip.Source } else { Join-Path $env:ProgramFiles '7-Zip\7z.exe' }
if (-not (Test-Path -LiteralPath $sevenZip)) { throw '7-Zip was not found, so the installer cannot be unpacked.' }

$temporary = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else { [IO.Path]::GetTempPath() }
$out = Join-Path $temporary ('installer-contents-' + [Guid]::NewGuid().ToString('N'))
try {
  & $sevenZip x -y "-o$out" (Resolve-Path -LiteralPath $Installer).Path | Out-Null
  if ($LASTEXITCODE -ne 0) { throw "7-Zip could not unpack $Installer ($LASTEXITCODE)." }

  $files = @(Get-ChildItem -LiteralPath $out -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll', '.cat' })
  $names = $files | ForEach-Object { $_.Name }
  foreach ($name in 'Uninstall.exe', 'System.dll', 'vss_gui.exe', 'vsscom_um.cat') {
    if ($names -notcontains $name) { throw "The installer holds no $name, or an uninstaller that was not signed." }
  }
  Write-Host "Checking $($files.Count) files in $Installer."
  & (Join-Path $PSScriptRoot 'verify-windows-signatures.ps1') -Mode $Mode -Files ($files | ForEach-Object { $_.FullName }) `
    -AllowElevation -SkipTimestamp:$SkipTimestamp
  if ($SummaryFile) {
    Add-Content -LiteralPath $SummaryFile -Encoding utf8 -Value @('', '### Contents of the Windows installer', '',
      "All $($files.Count) programs, libraries and catalogs in the installer are signed, the uninstaller and the NSIS helper DLLs included.")
  }
}
finally {
  if (Test-Path -LiteralPath $out) { Remove-Item -LiteralPath $out -Recurse -Force }
}
