#Requires -Version 5.1
<#
.SYNOPSIS
    Reads the position through the Windows Location API (System.Device.Location).

.DESCRIPTION
    Use it to see what Windows - not the driver - reports after FakeGPS.exe set ...
    Run it in Windows PowerShell 5.1.  The Windows location service and the access of
    desktop apps to location must be on.  Other apps may cache positions or poll at their
    own pace: a changed value here is the check, "FakeGPS.exe set succeeded" is not.
#>
[CmdletBinding()]
param([int]$TimeoutSeconds = 30)

Add-Type -AssemblyName System.Device

$watcher = New-Object System.Device.Location.GeoCoordinateWatcher([System.Device.Location.GeoPositionAccuracy]::High)
$started = $watcher.TryStart($false, [TimeSpan]::FromSeconds($TimeoutSeconds))
Write-Host "Watcher started: $started   Status: $($watcher.Status)   Permission: $($watcher.Permission)"

$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
while ($watcher.Position.Location.IsUnknown -and (Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 500
}

$location = $watcher.Position.Location
if ($location.IsUnknown) {
    Write-Warning "No position from Windows within $TimeoutSeconds s. Check: location service on, desktop-app access on, 'FakeGPS.exe status', the driver trace."
    $watcher.Stop()
    exit 1
}

'Latitude:            {0:F6}' -f $location.Latitude
'Longitude:           {0:F6}' -f $location.Longitude
'Horizontal accuracy: {0} m'  -f $location.HorizontalAccuracy
'Timestamp:           {0}'    -f $watcher.Position.Timestamp
$watcher.Stop()
