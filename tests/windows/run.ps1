# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
<#
.SYNOPSIS
  Do the screen-sharing trials on Windows, also on the lock screen.
.PARAMETER Programs
  The directory with one directory for each build of sharetrial.exe.
.PARAMETER Pictures
  The directory that gets the pictures and the logs.
.PARAMETER Native
  The build for the processor of this computer.
.PARAMETER SkipLock
  Do not lock the computer.
#>
param([Parameter(Mandatory)] [string] $Programs,
      [Parameter(Mandatory)] [string] $Pictures,
      [string] $Native = 'x64',
      [switch] $SkipLock)

$ErrorActionPreference = 'Stop'
$folder = (New-Item -ItemType Directory -Force $Pictures).FullName
$works = $true

# The build for Windows 95 also operates on current Windows.
foreach ($program in Get-ChildItem -Recurse $Programs -Filter sharetrial.exe) {
    $build = $program.Directory.Name
    Write-Host "== $build"
    & $program.FullName --save "$folder\$build-"
    if ($LASTEXITCODE -ne 0) { $works = $false }
}
if ($SkipLock) { exit [int](-not $works) }

$program = (Get-ChildItem -Recurse $Programs -Filter sharetrial.exe |
    Where-Object { $_.Directory.Name -like "*$Native" }).FullName
Write-Host '== Lock the computer'
& $program --only none --save "$folder\locked-" --lock

# Only the account SYSTEM can open the desktop of the lock screen. A service
# has this account, and starts a helper in the session of the monitor.
Write-Host '== Lock screen, as SYSTEM in the session of the monitor'
$log = "$folder\secure.log"
$helper = "$folder\helper.cmd"
"`"$program`" --secure-desktop --save `"$folder\logon-`" > `"$log`" 2>&1" | Set-Content -Encoding ascii $helper
$action = New-ScheduledTaskAction -Execute powershell.exe -Argument `
    "-NoProfile -ExecutionPolicy Bypass -File `"$PSScriptRoot\start-in-session.ps1`" -Command `"$helper`""
$system = New-ScheduledTaskPrincipal -UserId SYSTEM -LogonType ServiceAccount -RunLevel Highest
Register-ScheduledTask -Force -TaskName SolidVncTrial -Action $action -Principal $system | Out-Null
Start-ScheduledTask SolidVncTrial
foreach ($i in 1..45) {
    Start-Sleep 1
    if ((Test-Path $log) -and (Select-String -Quiet 'secure input mouse_event' $log)) { break }
}
Get-ScheduledTaskInfo SolidVncTrial | ForEach-Object { Write-Host "Task result: $($_.LastTaskResult)" }
Unregister-ScheduledTask -Confirm:$false SolidVncTrial
if (Test-Path $log) { Get-Content $log } else { Write-Host 'The helper gave no results.' }
exit [int](-not $works)
