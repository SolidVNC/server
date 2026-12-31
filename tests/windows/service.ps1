# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
<#
.SYNOPSIS
  Install the service, and connect to it on the desktop and on the lock screen.
.DESCRIPTION
  SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
  must be an administrator. The script locks the computer.
.PARAMETER Programs
  The directory with solidvnc-server.exe and vncprobe.exe.
.PARAMETER Pictures
  The directory that gets the pictures.
#>
param([Parameter(Mandatory)] [string] $Programs,
      [Parameter(Mandatory)] [string] $Pictures)

$ErrorActionPreference = 'Stop'
$folder = (New-Item -ItemType Directory -Force $Pictures).FullName
$programs = (Resolve-Path $Programs).Path
$settings = "$env:ProgramData\SolidVNC"
$port = 5996
$env:VNC_USER = $env:SOLIDVNC_TEST_USER
$env:VNC_PASSWORD = $env:SOLIDVNC_TEST_PASSWORD

<#
.SYNOPSIS
  Stop with a message and the activity log if a condition is not true.
.PARAMETER Good
  The condition.
.PARAMETER Message
  The message.
#>
function Confirm-That([bool] $Good, [string] $Message) {
    if ($Good) { return }
    Get-Content "$settings\activity.log" -ErrorAction SilentlyContinue
    Write-Host "FAILED: $Message"
    exit 1
}

<#
.SYNOPSIS
  Connect to the service until there is a picture, and count its colors.
.PARAMETER Name
  The name of the picture.
#>
function Get-Picture([string] $Name) {
    $picture = "$folder\service-$Name.ppm"
    foreach ($i in 1..10) {
        & "$programs\vncprobe.exe" -b 256 -o $picture "127.0.0.1::$port" | Out-Host
        if ($LASTEXITCODE -eq 0) { break }
        Start-Sleep 1
    }
    Confirm-That ($LASTEXITCODE -eq 0) "The client cannot connect ($Name)."
    $bytes = [IO.File]::ReadAllBytes($picture)
    $colors = [Collections.Generic.HashSet[int]]::new()
    for ($i = 20; $i + 2 -lt $bytes.Length; $i += 3 * 97) {
        [void] $colors.Add($bytes[$i] * 65536 + $bytes[$i + 1] * 256 + $bytes[$i + 2])
    }
    Write-Host "$Name`: $($colors.Count) colors"
    Confirm-That ($colors.Count -gt 1) "The picture has only one color ($Name)."
    return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}

<#
.SYNOPSIS
  Get the accounts of the helpers that operate now.
#>
function Get-HelperOwner {
    Get-CimInstance Win32_Process -Filter "Name = 'solidvnc-server.exe'" |
        Where-Object CommandLine -Like '*--helper*' |
        ForEach-Object { (Invoke-CimMethod $_ GetOwner).User }
}

# The first installation makes the directory, and the second one replaces the service.
& "$programs\solidvnc-server.exe" --install
Confirm-That ($LASTEXITCODE -eq 0) 'The first installation does not work.'
"port = $port`npermissions = $env:VNC_USER`:normal" | Set-Content -Encoding ascii "$settings\server.conf"
& "$programs\solidvnc-server.exe" --install
Confirm-That ($LASTEXITCODE -eq 0) 'The second installation does not work.'

$rights = icacls "$settings\server.key" | Out-String
Write-Host $rights
Confirm-That (($rights -split "`n" | Select-String ':\(').Count -eq 2) 'Other users can read the secret key.'

$desktop = Get-Picture desktop
$owner = Get-HelperOwner
Write-Host "The account of the helper on the desktop: $owner"
Confirm-That ($owner -eq $env:USERNAME) 'The helper on the desktop has the wrong account.'

rundll32.exe user32.dll,LockWorkStation
foreach ($i in 1..50) { if ((Get-HelperOwner) -eq 'SYSTEM') { break }; Start-Sleep -Milliseconds 200 }
$owner = Get-HelperOwner
Write-Host "The account of the helper on the lock screen: $owner"
Confirm-That ($owner -eq 'SYSTEM') 'The helper on the lock screen has the wrong account.'
Start-Sleep 3
Confirm-That ((Get-Picture lock-screen) -ne $desktop) 'The two pictures are equal.'

Get-Content "$settings\activity.log"
& "$programs\solidvnc-server.exe" --uninstall
Confirm-That ($LASTEXITCODE -eq 0) 'The service cannot be removed.'
Confirm-That (-not (Get-Service SolidVNCServer -ErrorAction SilentlyContinue)) 'The service is still there.'
Confirm-That (-not (Get-HelperOwner)) 'A helper still operates.'
Write-Host 'PASSED'
