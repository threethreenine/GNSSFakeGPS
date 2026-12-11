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

    Timestamping: RFC 3161 timestamp servers are tried in the order given by -TimestampUrl
    (plain http:// is the normal form; some signtool builds reject https:// URLs).  If none
    works the catalog is signed WITHOUT a timestamp, which is fine for a local test package
    (a timestamp only matters once the test certificate itself has expired).
    Use -NoTimestamp to skip timestamping entirely.
#>
[CmdletBinding()]
param(
    [ValidateSet('x64', 'ARM64')][string]$Platform = 'x64',
    [string]$OS,
    [string]$Subject = 'CN=FakeGPS Local Test Signing',
    [string]$Thumbprint,
    [string[]]$TimestampUrl = @(
        'http://timestamp.digicert.com',
        'http://timestamp.sectigo.com',
        'http://timestamp.globalsign.com/tsa/r6advanced1'
    ),
    [switch]$NoTimestamp
)

. "$PSScriptRoot\common.ps1"

# Signs $CatalogPath.  Returns $true if it was timestamped, $false if it was signed without
# a timestamp; throws only if signing itself fails.
function Invoke-SignCatalog {
    param(
        [Parameter(Mandatory)][string]$SignTool,
        [Parameter(Mandatory)][string]$CertThumbprint,
        [Parameter(Mandatory)][string]$CatalogPath,
        [string[]]$TimestampUrls = @(),
        [switch]$SkipTimestamp
    )

    $baseArgs = @('sign', '/v', '/fd', 'SHA256', '/sm', '/s', 'My', '/sha1', $CertThumbprint)

    if (-not $SkipTimestamp) {
        foreach ($url in $TimestampUrls) {
            Write-Host "Signing and timestamping via $url" -ForegroundColor Cyan
            $signArgs = $baseArgs + @('/tr', $url, '/td', 'SHA256', $CatalogPath)
            Write-Host ">> $SignTool $($signArgs -join ' ')" -ForegroundColor DarkGray
            & $SignTool @signArgs | Out-Host
            $code = $LASTEXITCODE
            if ($code -eq 0) { return $true }
            Write-Warning "Timestamp server $url did not work (signtool exit code $code)."
        }
        Write-Warning 'No timestamp server could be used: signing WITHOUT a timestamp (acceptable for a local test package).'
    }

    $signArgs = $baseArgs + @($CatalogPath)
    Write-Host ">> $SignTool $($signArgs -join ' ')" -ForegroundColor DarkGray
    & $SignTool @signArgs | Out-Host
    $code = $LASTEXITCODE
    if ($code -ne 0) { throw "signtool failed to sign the catalog (exit code $code)." }
    return $false
}

# --- main ---------------------------------------------------------------------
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
$timestamped = Invoke-SignCatalog -SignTool $signtool -CertThumbprint $cert.Thumbprint `
    -CatalogPath $cat -TimestampUrls $TimestampUrl -SkipTimestamp:$NoTimestamp

if ($timestamped) {
    Write-Host "Signed and timestamped: $cat" -ForegroundColor Green
} else {
    Write-Host "Signed (no timestamp): $cat" -ForegroundColor Green
}
Write-Host 'Next: .\verify-package.ps1  (the verifying machine must trust the certificate)'
