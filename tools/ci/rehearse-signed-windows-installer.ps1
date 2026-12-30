# Copyright (c) 2026 Virtual Serial Studio contributors
# SPDX-License-Identifier: GPL-3.0-or-later
<#
.SYNOPSIS
  Runs the signed path of the Windows installer without the release secrets.

.DESCRIPTION
  A pull request never signs, so the installer it builds holds unsigned driver files, and setup-driver.ps1 refuses
  them at the signature check, before it asks Windows anything. A signed run (SIGN_WINDOWS=test) gets past that check,
  because the files carry a signature (the hosted runner has test signing on). That once led setup-driver.ps1 to
  pnputil, which hung a release dry run for an hour while the pull request runs passed. setup-driver.ps1 now checks
  the signer of the catalog first and ends with exit 6 (not trusted) when it is not Microsoft's hardware publisher
  or in Trusted Publishers, so this rehearsal does not reach pnputil.

  This script copies the staged tree, signs the driver files in the copy with a throwaway certificate that nothing
  trusts (so they are signed, and by a publisher Windows does not know, exactly as the owner's test certificate
  looks to a hosted runner), builds a second installer from that copy and runs tools/ci/check-windows-installer.ps1
  on it: install, upgrade, uninstall. The result must be the same as for a real test-signed package: Studio
  installed, the driver refused as not trusted, nothing left after the uninstall, and no hang. It checks that the
  refusal for an untrusted signer happens before pnputil and that the installer and uninstaller cope with it; if
  the refusal were removed, pnputil would be called and the step would hang or end in another driver state. On a
  runner with test signing off the files are refused at the signature check, as in a pull request run, and the
  rehearsal then adds nothing.

  It also signs the uninstaller and the NSIS helper DLLs with the same certificate, in the two runs of cpack that a
  release makes (cmake/packaging/windows/nsis-signing.cmake), and checks that nothing in the installer is unsigned and
  that the installed uninstaller still carries its signature and works.

  The installer is not published and the certificate never leaves the runner.

.PARAMETER Stage
  The staged install tree, with the driver in bin\driver.

.PARAMETER CPackConfig
  build/<preset>/CPackConfig.cmake.

.PARAMETER SummaryFile
  A file to append a Markdown note to. In CI this is $env:GITHUB_STEP_SUMMARY.
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory)][string]$Stage,
  [Parameter(Mandatory)][string]$CPackConfig,
  [string]$SummaryFile = ''
)

$ErrorActionPreference = 'Stop'

$temporary = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else { [IO.Path]::GetTempPath() }
$work = Join-Path $temporary 'installer-rehearsal'
if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
$tree = Join-Path $work 'stage'
Copy-Item -LiteralPath (Resolve-Path $Stage).Path -Destination $tree -Recurse

$certificate = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Studio installer rehearsal (trusted by nobody)' -CertStoreLocation Cert:\CurrentUser\My
$out = Join-Path $work 'dist'
$plugins = Join-Path $work 'plugins'
$uninstaller = Join-Path $work 'Uninstall.exe'

function Add-Signature([string] $path) {
  $result = Set-AuthenticodeSignature -LiteralPath $path -Certificate $certificate -HashAlgorithm SHA256
  if (-not $result.SignerCertificate) { throw "Could not sign $path ($($result.StatusMessage))." }
  Write-Host "signed $path ($($result.Status))"
}

# Makes the installer from the copy. The option is what nsis-signing.cmake does with the uninstaller.
function Invoke-Pack([string] $uninstallerOption) {
  & cpack --config (Resolve-Path $CPackConfig).Path -G NSIS -B $out `
    -D "CPACK_INSTALLED_DIRECTORIES=$((Resolve-Path $tree).Path -replace '\\', '/');/" `
    -D 'CPACK_INSTALL_CMAKE_PROJECTS=' `
    -D 'CPACK_PACKAGE_FILE_NAME=rehearsal' `
    -D "VSS_NSIS_PLUGIN_DIR=$($plugins -replace '\\', '/')" `
    -D "$uninstallerOption=$($uninstaller -replace '\\', '/')"
  if ($LASTEXITCODE -ne 0) { throw "cpack failed with $LASTEXITCODE ($uninstallerOption)." }
}

$installer = Join-Path $out 'rehearsal.exe'
try {
  # Everything in the tree that carries no signature, which on a run that cannot sign is Studio and the driver.
  Get-ChildItem -LiteralPath $tree -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll', '.cat' } |
    Where-Object { (Get-AuthenticodeSignature -LiteralPath $_.FullName).Status -eq 'NotSigned' } |
    ForEach-Object { Add-Signature $_.FullName }
  New-Item -ItemType Directory -Path $plugins | Out-Null
  foreach ($target in 'x86-unicode', 'x86-ansi') {
    Copy-Item -Recurse (Join-Path ${env:ProgramFiles(x86)} "NSIS\Plugins\$target") $plugins
  }
  Get-ChildItem -LiteralPath $plugins -Recurse -Filter *.dll | ForEach-Object { Add-Signature $_.FullName }

  Invoke-Pack 'VSS_UNINSTALLER_EXPORT'
  if (-not (Test-Path -LiteralPath $uninstaller)) { throw 'cpack did not write the uninstaller out.' }
  Add-Signature $uninstaller
  Invoke-Pack 'VSS_UNINSTALLER_SIGNED'
  if (-not (Test-Path -LiteralPath $installer)) { throw 'cpack did not make the rehearsal installer.' }
}
finally {
  Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($certificate.Thumbprint)" -ErrorAction SilentlyContinue
}

& (Join-Path $PSScriptRoot 'check-installer-contents.ps1') -Installer $installer -Mode test -SkipTimestamp -SummaryFile $SummaryFile
& (Join-Path $PSScriptRoot 'check-windows-installer.ps1') -Phase Install -Installer $installer -SummaryFile $SummaryFile -RequireSignedUninstaller
& (Join-Path $PSScriptRoot 'check-windows-installer.ps1') -Phase Uninstall

if ($SummaryFile) {
  Add-Content -LiteralPath $SummaryFile -Encoding utf8 -Value @('', '### Windows installer, signed path', '',
    'The driver files were signed with a throwaway certificate that nothing trusts and the installer was installed, upgraded and uninstalled on this runner. setup-driver.ps1 refused the driver as not trusted before it called pnputil, which is what a test-signed release does on a runner that does not trust its certificate, and a pull request run otherwise never gets that far.')
}
