#Requires -Version 5.1
#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Creates the LOCAL TEST code-signing certificate used to sign the driver catalog.

.DESCRIPTION
    * The private key stays in Cert:\LocalMachine\My of the signing machine.
    * Only the public .cer is exported; copy that one to the test VM.
    * A PFX contains the private key - export it only with -ExportPfx, only when
      the signing machine must change, and keep it out of Git and out of the package.
    * This is NOT a Microsoft certificate and is trusted by nobody until you import it.
#>
[CmdletBinding()]
param(
    [string]$Subject = 'CN=FakeGPS Local Test Signing',
    [int]$Years = 2,
    [string]$OutDir,
    [switch]$ForceNew,
    [switch]$ExportPfx
)

. "$PSScriptRoot\common.ps1"

if (-not $OutDir) { $OutDir = Join-Path $RepoRoot 'driver\package' }
if (-not (Test-Path $OutDir)) { New-Item -ItemType Directory -Path $OutDir | Out-Null }

$cert = $null
if (-not $ForceNew) {
    $cert = Get-ChildItem Cert:\LocalMachine\My |
        Where-Object { $_.Subject -eq $Subject -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date).AddDays(30) } |
        Sort-Object NotAfter -Descending | Select-Object -First 1
    if ($cert) { Write-Host "Reusing the existing certificate (use -ForceNew to create another)." -ForegroundColor Yellow }
}

if (-not $cert) {
    $cert = New-SelfSignedCertificate `
        -Type CodeSigningCert `
        -Subject $Subject `
        -CertStoreLocation 'Cert:\LocalMachine\My' `
        -KeyAlgorithm RSA `
        -KeyLength 3072 `
        -HashAlgorithm SHA256 `
        -KeyExportPolicy Exportable `
        -NotAfter (Get-Date).AddYears($Years)
}

$cerPath = Join-Path $OutDir 'FakeGPS-LocalTest.cer'
Export-Certificate -Cert $cert -FilePath $cerPath | Out-Null

$cert | Format-List Subject, Thumbprint, NotAfter
Write-Host "Public certificate: $cerPath" -ForegroundColor Green
Write-Host 'Copy only this .cer to the test machine (install-test.ps1 imports it).'

if ($ExportPfx) {
    $password = Read-Host 'PFX password' -AsSecureString
    $pfxPath = Join-Path $OutDir 'FakeGPS-LocalTest.pfx'
    Export-PfxCertificate -Cert $cert -FilePath $pfxPath -Password $password | Out-Null
    Write-Host "PFX written to $pfxPath - it contains the PRIVATE KEY." -ForegroundColor Yellow
    Write-Host 'Keep it in a controlled location. Never commit it or ship it with the driver package.' -ForegroundColor Yellow
}
