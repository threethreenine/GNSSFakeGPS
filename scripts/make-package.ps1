#Requires -Version 5.1
<#
.SYNOPSIS
    Collects the stamped INF and the DLL of a finished build into driver\package\<Platform>.

.DESCRIPTION
    The INF in the source folder still contains architecture / UMDF version placeholders
    and is not installable.  Visual Studio's StampInf step produces the installable copy;
    this script picks that one (never the source INF).  The package folder ends up with
    exactly FakeGPSGnss.inf and FakeGPSGnss.dll.  The .cat is created by sign-package.ps1.

    -Configuration is optional: without it the configuration (Release / Debug) whose
    FakeGPSGnss.dll is newest is used.

    -StampWithStampInf is a fallback for when the build did not leave a stamped INF behind:
    it stamps a copy of the source INF with the WDK's stampinf.exe.  The UMDF version it
    writes must be one the test OS provides - prefer fixing the build over using this.
#>
[CmdletBinding()]
param(
    [ValidateSet('x64', 'ARM64')][string]$Platform = 'x64',
    [ValidateSet('Debug', 'Release')][string]$Configuration,
    [switch]$StampWithStampInf,
    [string]$UmdfVersion
)

. "$PSScriptRoot\common.ps1"

$project = Join-Path $RepoRoot 'driver\FakeGPSGnss'
$sourceInf = Join-Path $project 'FakeGPSGnss.inf'

function Get-Newest {
    param([string]$Root, [string]$Name)
    if (-not (Test-Path $Root)) { return $null }
    return Get-ChildItem -Path $Root -Recurse -Filter $Name -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
}

# --- which build? ---------------------------------------------------------------
if (-not $Configuration) {
    $best = $null
    foreach ($cfg in 'Release', 'Debug') {
        $d = Get-Newest -Root (Join-Path $project "bin\$Platform\$cfg") -Name 'FakeGPSGnss.dll'
        if ($d -and (-not $best -or $d.LastWriteTime -gt $best.Time)) {
            $best = [pscustomobject]@{ Configuration = $cfg; Time = $d.LastWriteTime }
        }
    }
    if (-not $best) {
        throw "No FakeGPSGnss.dll under driver\FakeGPSGnss\bin\$Platform\. The driver has not been built successfully for $Platform (check the build output), or it was built for another platform."
    }
    $Configuration = $best.Configuration
    Write-Host "Using the newest build: $Configuration|$Platform" -ForegroundColor Cyan
}

$roots = @(
    (Join-Path $project "bin\$Platform\$Configuration"),
    (Join-Path $project "obj\$Platform\$Configuration")
) | Where-Object { Test-Path $_ }
if (-not $roots) { throw "No build output for $Configuration|$Platform. Build that configuration first." }

# --- the DLL ----------------------------------------------------------------------
$dll = $roots | ForEach-Object { Get-Newest -Root $_ -Name 'FakeGPSGnss.dll' } |
    Where-Object { $_ } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $dll) { throw "FakeGPSGnss.dll not found for $Configuration|$Platform." }

# --- the stamped INF ----------------------------------------------------------------
$candidates = @(foreach ($root in $roots) {
    Get-ChildItem -Path $root -Recurse -Filter 'FakeGPSGnss.inf' -File -ErrorAction SilentlyContinue
})
$stamped = $candidates |
    Where-Object { -not (Test-InfHasUnstampedTokens -Path $_.FullName) } |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1

if (-not $stamped -and -not $StampWithStampInf) {
    Write-Host "`nINF files found for ${Configuration}|${Platform}:" -ForegroundColor Yellow
    if ($candidates.Count -eq 0) {
        Write-Host '  (none)'
    } else {
        $candidates | ForEach-Object {
            [pscustomobject]@{
                Path = $_.FullName.Substring($project.Length + 1)
                HasPlaceholders = (Test-InfHasUnstampedTokens -Path $_.FullName)
                Modified = $_.LastWriteTime
            }
        } | Format-Table -AutoSize | Out-String -Width 200 | Write-Host
    }
    Write-Host 'The build did not leave an installable (stamped) FakeGPSGnss.inf behind.' -ForegroundColor Yellow
    Write-Host '  * Check the build output for StampInf / InfVerif lines and for errors in the INF.'
    Write-Host '  * Make sure the DRIVER project itself built (not only the client).'
    Write-Host '  * Or, as a fallback, run this script with -StampWithStampInf (see its help).'
    throw 'No stamped FakeGPSGnss.inf found.'
}

# --- assemble the package -------------------------------------------------------------
$package = Get-PackageDirectory -Platform $Platform
if (-not (Test-Path $package)) { New-Item -ItemType Directory -Path $package | Out-Null }

# Start clean: a stale .cat would not match the new files.
Get-ChildItem -Path $package -File | Where-Object { $_.Name -ne '.gitkeep' } | Remove-Item -Force

$packageInf = Join-Path $package 'FakeGPSGnss.inf'
if ($stamped) {
    Copy-Item -Path $stamped.FullName -Destination $packageInf
} else {
    # Fallback: stamp a copy of the source INF ourselves.
    $stampinf = Resolve-KitTool -Name 'stampinf.exe'
    if (-not $UmdfVersion) {
        $umdfRoot = Join-Path (Get-WindowsKitRoot) 'Include\wdf\umdf'
        $newest = Get-ChildItem -Path $umdfRoot -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match '^2\.\d+$' } |
            Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
        if (-not $newest) { throw 'Cannot detect the UMDF version; pass -UmdfVersion (for example 2.33.0).' }
        $UmdfVersion = "$($newest.Name).0"
    }
    Write-Warning "Stamping with UMDF $UmdfVersion. The test OS must provide this UMDF version, otherwise the install fails."
    Copy-Item -Path $sourceInf -Destination $packageInf
    $arch = if ($Platform -eq 'ARM64') { 'arm64' } else { 'amd64' }
    Invoke-Native -File $stampinf -Arguments @('-f', $packageInf, '-d', '*', '-a', $arch, '-u', $UmdfVersion, '-v', '*') | Out-Null
    if (Test-InfHasUnstampedTokens -Path $packageInf) { throw 'stampinf did not replace all placeholders.' }
}
Copy-Item -Path $dll.FullName -Destination (Join-Path $package 'FakeGPSGnss.dll')

Write-Host "Package folder: $package  ($Configuration|$Platform)" -ForegroundColor Green
Get-ChildItem -Path $package -File | Where-Object { $_.Name -ne '.gitkeep' } | ForEach-Object {
    $hash = (Get-FileHash -Path $_.FullName -Algorithm SHA256).Hash
    '{0,-20} {1,10} bytes  SHA256 {2}' -f $_.Name, $_.Length, $hash
}
Write-Host 'Next: .\sign-package.ps1  (as administrator)'
