#Requires -Version 5.1
#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Generates FakeGPSGnss.cat with Inf2Cat and signs it with the local test certificate.

.DESCRIPTION
    ORDER MATTERS: build the DLL -> finalise the INF -> make-package -> Inf2Cat -> sign the CAT.
    The catalog holds hashes of the package files.  Change the INF or the DLL after this
    step and you must run make-package.ps1 and this script again.  Never edit a CAT by hand.

    Only the OS you actually test on goes into /os (default: Windows 11 25H2).
    Check the identifiers your Inf2Cat knows with:  Inf2Cat /?
#>
[CmdletBinding()]
param(
    [ValidateSet('x64', 'ARM64')][string]$Platform = 'x64',
    [string]$OS,
    [string]$Subject = 'CN=FakeGPS Local Test Signing',
    [string]$Thumbprint,
    [string]$TimestampUrl = 'https://timestamp.digicert.com',
    [switch]$NoTimestamp
)

. "$PSScriptRoot\common.ps1"

if (-not $OS) { $OS = if ($Platform -eq 'ARM64') { '10_25H2_ARM64' } else { '10_25H2_X64' } }

$package = Get-PackageDirectory -Platform $Platform
foreach ($name in 'FakeGPSGnss.inf', 'FakeGPSGnss.dll') {
    if (-not (Test-Path (Join-Path $package $name))) { throw "$name is missing in $package. Run .\make-package.ps1 first." }
}

# --- certificate -------------------------------------------------------------
if ($Thumbprint) {
    $cert = Get-Item -Path "Cert:\LocalMachine\My\$Thumbprint" -ErrorAction SilentlyContinue
} else {
    $candidates = @(Get-ChildItem Cert:\LocalMachine\My |
        Where-Object { $_.Subject -eq $Subject -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date) } |
        Sort-Object NotAfter -Descending)
    if ($candidates.Count -gt 1) {
        Write-Warning "$($candidates.Count) certificates match '$Subject'; using the one that expires last. Pass -Thumbprint to choose."
    }
    $cert = $candidates | Select-Object -First 1
}
if (-not $cert) { throw "No valid certificate with a private key found. Run .\create-test-cert.ps1 first." }
Write-Host "Signing with: $($cert.Subject)  [$($cert.Thumbprint)]" -ForegroundColor Cyan

# --- catalog -----------------------------------------------------------------
$cat = Join-Path $package 'FakeGPSGnss.cat'
if (Test-Path $cat) { Remove-Item $cat -Force }

$inf2cat = Resolve-KitTool -Name 'Inf2Cat.exe'
Invoke-Native -File $inf2cat -Arguments @("/driver:$package", "/os:$OS", '/verbose') | Out-Null
if (-not (Test-Path $cat)) { throw 'Inf2Cat did not produce FakeGPSGnss.cat.' }

# --- signature ---------------------------------------------------------------
$signtool = Resolve-KitTool -Name 'signtool.exe'
$signArgs = @('sign', '/v', '/fd', 'SHA256', '/sm', '/s', 'My', '/sha1', $cert.Thumbprint)
if (-not $NoTimestamp) { $signArgs += @('/tr', $TimestampUrl, '/td', 'SHA256') }
$signArgs += $cat

try {
    Invoke-Native -File $signtool -Arguments $signArgs | Out-Null
} catch {
    if (-not $NoTimestamp) {
        Write-Warning 'Signing failed. If the machine cannot reach the timestamp server, retry with -NoTimestamp.'
    }
    throw
}

Write-Host "Signed: $cat" -ForegroundColor Green
Write-Host 'Next: .\verify-package.ps1  (the verifying machine must trust the certificate)'
