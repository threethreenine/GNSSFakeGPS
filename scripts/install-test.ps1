#Requires -Version 5.1
#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Installs the signed FakeGPS test package on THIS machine (use a disposable test VM).

.DESCRIPTION
    1. optionally trusts the local test certificate (LocalMachine\Root + TrustedPublisher)
    2. checks that Windows test signing is on (does not turn it on unless -EnableTestSigning)
    3. creates the Root\FakeGPSGnss device (devcon) or updates the driver package (pnputil)

    Take a VM snapshot first.  Importing a certificate into Root is a security decision:
    the script shows subject and thumbprint and asks for confirmation (-Confirm:$false to skip).
    "Test signing" is a Windows test mode - never leave a daily-use machine in it.
    If the Secure Boot policy refuses the bcdedit change, do not work around it with
    unknown scripts: use a VM with Secure Boot off, or follow your organisation's process.
#>
[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
    [ValidateSet('x64', 'ARM64')][string]$Platform = 'x64',
    [string]$CertificatePath,
    [string]$DevconPath,
    [switch]$SkipCertificateImport,
    [switch]$EnableTestSigning
)

. "$PSScriptRoot\common.ps1"

$package = Get-PackageDirectory -Platform $Platform
$inf = Join-Path $package 'FakeGPSGnss.inf'
$cat = Join-Path $package 'FakeGPSGnss.cat'
foreach ($f in $inf, $cat, (Join-Path $package 'FakeGPSGnss.dll')) {
    if (-not (Test-Path $f)) { throw "Package incomplete, missing: $f  (run make-package.ps1 and sign-package.ps1)" }
}

# --- 1. certificate trust ---------------------------------------------------
if (-not $SkipCertificateImport) {
    if (-not $CertificatePath) { $CertificatePath = Join-Path $RepoRoot 'driver\package\FakeGPS-LocalTest.cer' }
    if (-not (Test-Path $CertificatePath)) {
        throw "Certificate not found: $CertificatePath  (copy FakeGPS-LocalTest.cer next to the package, or pass -CertificatePath / -SkipCertificateImport)"
    }
    $cer = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2 -ArgumentList $CertificatePath
    Write-Host "Certificate: $($cer.Subject)  [$($cer.Thumbprint)]  expires $($cer.NotAfter)" -ForegroundColor Cyan

    foreach ($storeName in 'Root', 'TrustedPublisher') {
        $store = "Cert:\LocalMachine\$storeName"
        if (Test-Path (Join-Path $store $cer.Thumbprint)) {
            Write-Host "already trusted in $storeName"
        } elseif ($PSCmdlet.ShouldProcess("LocalMachine\$storeName", "Trust test certificate $($cer.Thumbprint)")) {
            Import-Certificate -FilePath $CertificatePath -CertStoreLocation $store | Out-Null
            Write-Host "imported into $storeName" -ForegroundColor Green
        } else {
            throw "Certificate not trusted in $storeName; the package cannot be installed."
        }
    }
}

# --- 2. test signing --------------------------------------------------------
# SystemStartOptions lists the boot options that are in effect right now (locale independent);
# bcdedit only shows the stored setting, which differs until the next reboot.
$startOptions = Get-ItemPropertyValue -Path 'HKLM:\SYSTEM\CurrentControlSet\Control' -Name 'SystemStartOptions' -ErrorAction SilentlyContinue
$testSigning = [bool]($startOptions -match 'TESTSIGNING')
if ($testSigning) {
    Write-Host 'Test signing: ON' -ForegroundColor Green
} elseif ($EnableTestSigning) {
    Write-Warning 'Turning test signing on (this machine will show the Test Mode watermark).'
    if ($PSCmdlet.ShouldProcess('this computer', 'bcdedit /set testsigning on')) {
        & bcdedit.exe /set testsigning on
        if ($LASTEXITCODE -ne 0) {
            throw 'bcdedit failed (Secure Boot policy? BitLocker?). Use a test VM with Secure Boot disabled, back up the BitLocker recovery key first, and do not bypass this with unknown scripts.'
        }
        Write-Host 'Test signing enabled. Reboot (shutdown /r /t 0), then run this script again.' -ForegroundColor Yellow
        return
    }
    throw 'Test signing is required for this package and was not enabled.'
} else {
    throw 'Test signing is OFF. Enable it on the test VM (bcdedit /set testsigning on, then reboot) or run this script with -EnableTestSigning.'
}

# --- 3. device / driver package ---------------------------------------------
$sig = Get-AuthenticodeSignature -FilePath $cat
if ($sig.Status -ne 'Valid') {
    Write-Warning "Catalog signature status: $($sig.Status). Installation will most likely be refused until the certificate is trusted."
}

if (-not $DevconPath) { $DevconPath = Find-KitTool -Name 'devcon.exe' -SubDir 'Tools' }
if (-not $DevconPath) {
    $cmd = Get-Command devcon.exe -ErrorAction SilentlyContinue
    if ($cmd) { $DevconPath = $cmd.Source }
}
if (-not $DevconPath) { throw 'devcon.exe not found. Copy it from the WDK (Tools\<version>\<arch>) and pass -DevconPath.' }

$existing = (& $DevconPath find $script:HardwareId) -join "`n"
$deviceExists = ($existing -match [regex]::Escape($script:HardwareId.ToUpper())) -or ($existing -match '(?im)^ROOT\\')

if ($deviceExists) {
    Write-Host 'Device node exists: updating the driver package.'
    Invoke-Native -File 'pnputil.exe' -Arguments @('/add-driver', $inf, '/install') | Out-Null
} else {
    Write-Host 'Creating the Root\FakeGPSGnss device.'
    $code = Invoke-Native -File $DevconPath -Arguments @('install', $inf, $script:HardwareId) -OkExitCodes @(0, 1)
    if ($code -eq 1) { Write-Warning 'devcon reports that a reboot is required.' }
}

Invoke-Native -File 'pnputil.exe' -Arguments @('/scan-devices') | Out-Null

Write-Host "`nDevice state:" -ForegroundColor Cyan
$devices = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
    Where-Object { $_.InstanceId -like 'ROOT\*' -and $_.FriendlyName -like 'FakeGPS*' })
if ($devices.Count -eq 0) {
    Write-Warning 'No present device with the FakeGPS hardware id. Check Device Manager and the DriverFrameworks-UserMode event log.'
} else {
    $devices | Format-Table FriendlyName, Status, Class, InstanceId -AutoSize | Out-String -Width 200 | Write-Host
}
Write-Host 'Next: FakeGPS.exe status   (elevated)   then   FakeGPS.exe set 1.3521 103.8198'
