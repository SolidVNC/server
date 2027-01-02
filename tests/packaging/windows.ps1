# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
<#
.SYNOPSIS
  Install the server without questions, start the service, install an update and remove the server.
.DESCRIPTION
  The caller must be an administrator. Use the script only on a computer that you do not need.
.PARAMETER Package
  The installer.
.PARAMETER Update
  The same installer with a higher version.
#>
param([Parameter(Mandatory)] [string] $Package,
      [Parameter(Mandatory)] [string] $Update)

$ErrorActionPreference = 'Stop'
$log = "$env:TEMP\installer.log"

<#
.SYNOPSIS
  Stop with a message and the log of the installer if a condition is not true.
.PARAMETER Good
  The condition.
.PARAMETER Message
  The message.
#>
function Confirm-That([bool] $Good, [string] $Message) {
    if ($Good) { return }
    Get-Content $log -Tail 300 | Out-Host
    Write-Host "FAILED: $Message"
    exit 1
}

<#
.SYNOPSIS
  Start Windows Installer without a window, and wait for its end.
.PARAMETER Arguments
  The arguments.
.OUTPUTS
  The exit code.
#>
function Invoke-Installer([string[]] $Arguments) {
    $process = Start-Process msiexec.exe ($Arguments + '/qn', '/norestart', '/l*v', $log) -Wait -PassThru
    Write-Host "msiexec $Arguments`: $($process.ExitCode)"
    return $process.ExitCode
}

<#
.SYNOPSIS
  Get the versions of the server in the list of the installed programs.
#>
function Get-InstalledVersion {
    $keys = 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*',
            'HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*'
    @(Get-ItemProperty $keys -ErrorAction SilentlyContinue | Where-Object DisplayName -EQ 'SolidVNC Server').DisplayVersion
}

<#
.SYNOPSIS
  Make sure that the service operates with the installed program.
.PARAMETER When
  The time of the check, for the message.
#>
function Confirm-Service([string] $When) {
    $service = Get-CimInstance Win32_Service -Filter 'Name = "SolidVNCServer"'
    Confirm-That ($service.State -eq 'Running') "The service does not operate $When."
    $script:program = (Get-Process -Id $service.ProcessId).Path
    Write-Host "The service operates ($program)."
    Confirm-That ($program -like 'C:\Program Files*\SolidVNC\solidvnc-server.exe') "The service uses a wrong program $When."
}

$Package = (Resolve-Path $Package).Path
$Update = (Resolve-Path $Update).Path

Confirm-That ((Invoke-Installer '/i', $Package) -eq 0) 'The installation failed.'
Confirm-That ($null -eq (Get-Service SolidVNCServer -ErrorAction SilentlyContinue)) 'The installer started the service without SERVICE=1.'
Confirm-That (Test-Path "$env:ProgramData\Microsoft\Windows\Start Menu\Programs\SolidVNC Server.lnk") 'The Start menu has no shortcut.'
Confirm-That ((Invoke-Installer '/x', $Package) -eq 0) 'The installer cannot remove the server without a service.'

Confirm-That ((Invoke-Installer '/i', $Package, 'SERVICE=1') -eq 0) 'The installation with the service failed.'
Confirm-Service 'after the installation'
$version = Get-InstalledVersion

Confirm-That ((Invoke-Installer '/i', $Update) -eq 0) 'The update failed.'
Confirm-Service 'after the update'
$newVersion = Get-InstalledVersion
Write-Host "The update changed the version from $version to $newVersion."
Confirm-That (@($newVersion).Count -eq 1 -and [version] "$newVersion" -gt [version] "$version") 'The update did not remove the old version.'

Confirm-That ((Invoke-Installer '/i', $Package) -ne 0) 'The installer put an old version in the place of a newer one.'
Confirm-Service 'after the old installer'

Confirm-That ((Invoke-Installer '/x', $Update) -eq 0) 'The installer cannot remove the server.'
Confirm-That ($null -eq (Get-Service SolidVNCServer -ErrorAction SilentlyContinue)) 'The service stays.'
Confirm-That (-not (Test-Path $program)) 'The program stays.'
Confirm-That (Test-Path "$env:ProgramData\SolidVNC\server.key") 'The installer removed the identity of the computer.'
Write-Host PASSED
# The last failure of a program is an expected one.
exit 0
