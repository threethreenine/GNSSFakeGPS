#Requires -Version 5.1
#Requires -RunAsAdministrator
<#
.SYNOPSIS
    Removes the FakeGPS test device and its driver package; optionally the test certificate.

.DESCRIPTION
    Uninstall BEFORE turning test signing off.  The driver package is found by its
    original name through the DISM cmdlets (pnputil output is localised, so it is not parsed).
    /force is never used.  Certificates are removed only with -RemoveCertificate and only
    after the matching subject/thumbprint list was shown and confirmed.
#>
[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
    [string]$DevconPath,
    [switch]$RemoveCertificate,
    [string]$Subject = 'CN=FakeGPS Local Test Signing'
)

. "$PSScriptRoot\common.ps1"

# --- device -------------------------------------------------------------------
if (-not $DevconPath) { $DevconPath = Find-KitTool -Name 'devcon.exe' -SubDir 'Tools' }
if (-not $DevconPath) {
    $cmd = Get-Command devcon.exe -ErrorAction SilentlyContinue
    if ($cmd) { $DevconPath = $cmd.Source }
}
if ($DevconPath) {
    if ($PSCmdlet.ShouldProcess($script:HardwareId, 'Remove the device node')) {
        Invoke-Native -File $DevconPath -Arguments @('remove', $script:HardwareId) -OkExitCodes @(0, 1) | Out-Null
    }
} else {
    Write-Warning 'devcon.exe not found: remove "FakeGPS Virtual GNSS Device" in Device Manager (System devices) instead.'
}

# --- driver package -------------------------------------------------------------
$packages = @(Get-WindowsDriver -Online -All |
    Where-Object { $_.OriginalFileName -like '*\fakegpsgnss.inf_*\fakegpsgnss.inf' })
if ($packages.Count -eq 0) {
    Write-Host 'No FakeGPSGnss driver package in the driver store.'
}
foreach ($p in $packages) {
    Write-Host "Driver package: $($p.Driver)  provider=$($p.ProviderName)  version=$($p.Version)  date=$($p.Date)"
    if ($PSCmdlet.ShouldProcess($p.Driver, 'pnputil /delete-driver /uninstall')) {
        Invoke-Native -File 'pnputil.exe' -Arguments @('/delete-driver', $p.Driver, '/uninstall') | Out-Null
    }
}

# --- certificate ----------------------------------------------------------------
if ($RemoveCertificate) {
    foreach ($storeName in 'Root', 'TrustedPublisher', 'My') {
        $found = @(Get-ChildItem "Cert:\LocalMachine\$storeName" | Where-Object { $_.Subject -eq $Subject })
        foreach ($c in $found) {
            Write-Host "Certificate in ${storeName}: $($c.Subject)  [$($c.Thumbprint)]  expires $($c.NotAfter)"
            if ($storeName -eq 'My' -and $c.HasPrivateKey) {
                Write-Warning 'This one holds the signing PRIVATE KEY. Removing it means you can no longer re-sign packages with it.'
            }
            if ($PSCmdlet.ShouldProcess("LocalMachine\$storeName\$($c.Thumbprint)", 'Remove certificate')) {
                Remove-Item -LiteralPath $c.PSPath
            }
        }
    }
}

Write-Host "`nDone. You can now turn test signing off:  bcdedit /set testsigning off  (then reboot)."
