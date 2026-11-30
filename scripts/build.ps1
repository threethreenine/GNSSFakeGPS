#Requires -Version 5.1
<#
.SYNOPSIS
    Builds the FakeGPS driver, client library and CLI with MSBuild.

.EXAMPLE
    .\build.ps1                       # Release x64, everything
    .\build.ps1 -Configuration Debug  # Debug x64
    .\build.ps1 -DriverOnly           # driver only
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
    [ValidateSet('x64', 'ARM64')][string]$Platform = 'x64',
    [switch]$DriverOnly
)

. "$PSScriptRoot\common.ps1"

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$msbuild = $null
if (Test-Path $vswhere) {
    $msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
}
if (-not $msbuild) {
    $cmd = Get-Command msbuild.exe -ErrorAction SilentlyContinue
    if ($cmd) { $msbuild = $cmd.Source }
}
if (-not $msbuild) {
    throw 'MSBuild not found. Install Visual Studio 2022 with "Desktop development with C++" and the matching WDK extension.'
}

$solution = if ($DriverOnly) { Join-Path $RepoRoot 'driver\FakeGPSGnss.sln' } else { Join-Path $RepoRoot 'FakeGPS2.sln' }

Invoke-Native -File $msbuild -Arguments @(
    $solution, '/m', '/nologo', '/v:minimal',
    "/p:Configuration=$Configuration", "/p:Platform=$Platform"
) | Out-Null

Write-Host "Build finished: $Configuration|$Platform" -ForegroundColor Green
Write-Host "Next: .\make-package.ps1 -Platform $Platform -Configuration $Configuration"
