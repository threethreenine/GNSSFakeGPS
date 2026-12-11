# Shared helpers for the FakeGPS scripts.  Dot-source it:  . "$PSScriptRoot\common.ps1"
# ASCII only on purpose (Windows PowerShell 5.1 reads BOM-less files as ANSI).

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$script:RepoRoot = Split-Path -Parent $PSScriptRoot
$script:DefaultSubject = 'CN=FakeGPS Local Test Signing'
$script:HardwareId = 'Root\FakeGPSGnss'

function Test-IsAdministrator {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    return ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-WindowsKitRoot {
    $keys = @(
        'HKLM:\SOFTWARE\Wow6432Node\Microsoft\Windows Kits\Installed Roots',
        'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots'
    )
    foreach ($key in $keys) {
        $item = Get-ItemProperty -Path $key -Name KitsRoot10 -ErrorAction SilentlyContinue
        if ($item -and $item.KitsRoot10 -and (Test-Path $item.KitsRoot10)) { return $item.KitsRoot10 }
    }
    $pf86 = ${env:ProgramFiles(x86)}
    if ($pf86) {
        $default = Join-Path $pf86 'Windows Kits\10\'
        if (Test-Path $default) { return $default }
    }
    return $null
}

# Newest copy of a tool under "<kits>\<subdir>\<version>\<arch>\<name>", else PATH.
function Find-KitTool {
    param(
        [Parameter(Mandatory)][string]$Name,
        [string]$SubDir = 'bin',
        [string[]]$Arch = @('x64', 'x86', 'arm64')
    )
    $root = Get-WindowsKitRoot
    if ($root) {
        $base = Join-Path $root $SubDir
        if (Test-Path $base) {
            $versions = Get-ChildItem -Path $base -Directory |
                Where-Object { $_.Name -match '^\d+\.\d+\.\d+\.\d+$' } |
                Sort-Object { [version]$_.Name } -Descending
            foreach ($v in $versions) {
                foreach ($a in $Arch) {
                    $candidate = Join-Path $v.FullName (Join-Path $a $Name)
                    if (Test-Path $candidate) { return $candidate }
                }
            }
        }
    }
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

function Resolve-KitTool {
    param([Parameter(Mandatory)][string]$Name, [string]$SubDir = 'bin')
    $path = Find-KitTool -Name $Name -SubDir $SubDir
    if (-not $path) {
        throw "$Name was not found. Install the Windows SDK / WDK (Windows Kits 10) or add it to PATH."
    }
    return $path
}

function Get-PackageDirectory {
    param([Parameter(Mandatory)][string]$Platform)
    return (Join-Path $script:RepoRoot "driver\package\$Platform")
}

function Invoke-Native {
    # Runs an executable, streams its output, throws on a non-zero exit code.
    param([Parameter(Mandatory)][string]$File, [string[]]$Arguments = @(), [int[]]$OkExitCodes = @(0))
    Write-Host ">> $File $($Arguments -join ' ')" -ForegroundColor DarkGray
    # Out-Host: show the tool's output without polluting this function's return value.
    & $File @Arguments | Out-Host
    $code = $LASTEXITCODE
    if ($OkExitCodes -notcontains $code) {
        throw "$([IO.Path]::GetFileName($File)) failed with exit code $code."
    }
    return $code
}

# True if the INF still contains a stampinf placeholder ($ARCH$, $UMDFVERSION$, $KMDFVERSION$)
# in a non-comment part of a line.  Comments (everything after ';') are ignored on purpose:
# a stamped INF may legitimately mention the placeholder names in a comment.
function Test-InfHasUnstampedTokens {
    param([Parameter(Mandatory)][string]$Path)
    foreach ($line in (Get-Content -Path $Path)) {
        $code = ($line -split ';', 2)[0]
        if ($code -match '\$(ARCH|UMDFVERSION|KMDFVERSION)\$') { return $true }
    }
    return $false
}
