#Requires -Version 5.1
<#
.SYNOPSIS
    Checks the driver package before it goes to the test VM.

.DESCRIPTION
    * package contents (INF, DLL, CAT - nothing else)
    * INF is the stamped one (no $ARCH$ / $UMDFVERSION$ left) and names the right catalog
    * CAT signature, and that the CAT covers the INF and the DLL
    signtool verify only succeeds if the machine trusts the test certificate
    (import the .cer into LocalMachine\Root and \TrustedPublisher first).
#>
[CmdletBinding()]
param([ValidateSet('x64', 'ARM64')][string]$Platform = 'x64')

. "$PSScriptRoot\common.ps1"

$package = Get-PackageDirectory -Platform $Platform
$failures = New-Object System.Collections.Generic.List[string]
function Fail([string]$message) { $script:failures.Add($message); Write-Host "FAIL  $message" -ForegroundColor Red }
function Pass([string]$message) { Write-Host "ok    $message" -ForegroundColor Green }

$inf = Join-Path $package 'FakeGPSGnss.inf'
$dll = Join-Path $package 'FakeGPSGnss.dll'
$cat = Join-Path $package 'FakeGPSGnss.cat'

foreach ($f in $inf, $dll, $cat) {
    if (Test-Path $f) { Pass "present: $([IO.Path]::GetFileName($f))" } else { Fail "missing: $f" }
}

$extra = Get-ChildItem -Path $package -File -ErrorAction SilentlyContinue |
    Where-Object { @('FakeGPSGnss.inf', 'FakeGPSGnss.dll', 'FakeGPSGnss.cat', '.gitkeep') -notcontains $_.Name }
foreach ($e in $extra) { Fail "unexpected file in the package folder (keys/pfx/pdb do not belong here): $($e.Name)" }

if (Test-Path $inf) {
    $text = Get-Content -Path $inf -Raw
    if ($text -match '\$ARCH\$|\$UMDFVERSION\$') { Fail 'INF still contains $ARCH$/$UMDFVERSION$ (not stamped)' } else { Pass 'INF is stamped' }
    if ($text -match '(?im)^\s*CatalogFile\s*=\s*FakeGPSGnss\.cat\s*$') { Pass 'INF CatalogFile = FakeGPSGnss.cat' } else { Fail 'INF CatalogFile does not name FakeGPSGnss.cat' }
    if ($text -match [regex]::Escape($script:HardwareId)) { Pass "INF hardware id $script:HardwareId" } else { Fail "INF does not contain $script:HardwareId" }
}

if ((Test-Path $cat) -and (Test-Path $inf) -and (Test-Path $dll)) {
    $signtool = Resolve-KitTool -Name 'signtool.exe'

    & $signtool verify /v /pa $cat
    if ($LASTEXITCODE -eq 0) { Pass 'catalog signature is valid and trusted' }
    else { Fail 'catalog signature check failed (is the test certificate trusted on this machine? was the CAT generated after the last file change?)' }

    foreach ($member in $inf, $dll) {
        & $signtool verify /v /pa /c $cat $member
        if ($LASTEXITCODE -eq 0) { Pass "catalog covers $([IO.Path]::GetFileName($member))" }
        else { Fail "catalog does not cover $([IO.Path]::GetFileName($member))" }
    }

    $sig = Get-AuthenticodeSignature -FilePath $cat
    Write-Host ("Signer: {0}  [{1}]" -f $sig.SignerCertificate.Subject, $sig.SignerCertificate.Thumbprint)
}

if ($failures.Count -gt 0) {
    Write-Host "`n$($failures.Count) problem(s) found." -ForegroundColor Red
    exit 1
}
Write-Host "`nPackage verified." -ForegroundColor Green
