#Requires -Version 5.1
<#
.SYNOPSIS
    Collects the stamped INF and the DLL of a finished build into driver\package\<Platform>.

.DESCRIPTION
    The INF in the source folder still contains $ARCH$ / $UMDFVERSION$ and is not
    installable.  Visual Studio's StampInf step produces the installable copy;
    this script picks that one (never the source INF) and refuses to continue if
    it only finds the unstamped file.  The package folder ends up with exactly:
    FakeGPSGnss.inf and FakeGPSGnss.dll.  The .cat is created by sign-package.ps1.
#>
[CmdletBinding()]
param(
    [ValidateSet('x64', 'ARM64')][string]$Platform = 'x64',
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release'
)

. "$PSScriptRoot\common.ps1"

$project = Join-Path $RepoRoot 'driver\FakeGPSGnss'
$searchRoots = @(
    (Join-Path $project "bin\$Platform\$Configuration"),
    (Join-Path $project "obj\$Platform\$Configuration")
) | Where-Object { Test-Path $_ }

if (-not $searchRoots) {
    throw "No build output for $Configuration|$Platform. Run .\build.ps1 first."
}

$infs = foreach ($root in $searchRoots) {
    Get-ChildItem -Path $root -Recurse -Filter 'FakeGPSGnss.inf' -ErrorAction SilentlyContinue
}
$stamped = $infs |
    Where-Object { -not (Select-String -Path $_.FullName -Pattern '\$ARCH\$|\$UMDFVERSION\$' -Quiet) } |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $stamped) {
    throw 'No stamped FakeGPSGnss.inf found (only the source INF with $ARCH$ tokens). Build with the WDK/Visual Studio so that StampInf runs.'
}

$dll = foreach ($root in $searchRoots) {
    Get-ChildItem -Path $root -Recurse -Filter 'FakeGPSGnss.dll' -ErrorAction SilentlyContinue
}
$dll = $dll | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $dll) { throw 'FakeGPSGnss.dll not found in the build output.' }

$package = Get-PackageDirectory -Platform $Platform
if (-not (Test-Path $package)) { New-Item -ItemType Directory -Path $package | Out-Null }

# Start clean: a stale .cat would not match the new files.
Get-ChildItem -Path $package -File | Where-Object { $_.Name -ne '.gitkeep' } | Remove-Item -Force

Copy-Item -Path $stamped.FullName -Destination (Join-Path $package 'FakeGPSGnss.inf')
Copy-Item -Path $dll.FullName -Destination (Join-Path $package 'FakeGPSGnss.dll')

Write-Host "Package folder: $package" -ForegroundColor Green
Get-ChildItem -Path $package -File | Where-Object { $_.Name -ne '.gitkeep' } | ForEach-Object {
    $hash = (Get-FileHash -Path $_.FullName -Algorithm SHA256).Hash
    '{0,-20} {1,10} bytes  SHA256 {2}' -f $_.Name, $_.Length, $hash
}
Write-Host 'Next: .\sign-package.ps1  (as administrator)'
