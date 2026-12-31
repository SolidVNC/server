# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
<#
.SYNOPSIS
  Install the service, connect to it on the desktop and on the lock screen, and unlock the computer.
.DESCRIPTION
  SOLIDVNC_TEST_USER and SOLIDVNC_TEST_PASSWORD give the account. The caller
  must be an administrator. The script changes the password of the caller.
.PARAMETER Programs
  The directory with solidvnc-server.exe, vncprobe.exe and sendkeys.exe.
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
    Get-WinEvent -ErrorAction SilentlyContinue -MaxEvents 5 -FilterHashtable @{ LogName = 'Application'; ProviderName = 'SolidVNCServer' } |
        ForEach-Object { $_.Properties.Value }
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
        ForEach-Object { (Invoke-CimMethod -InputObject $_ -MethodName GetOwner).User }
}

<#
.SYNOPSIS
  Wait until the helper has an account.
.PARAMETER Name
  The name of the account.
.OUTPUTS
  False if this uses too much time.
#>
function Wait-HelperOwner([string] $Name) {
    foreach ($i in 1..50) {
        $owner = Get-HelperOwner
        if ($owner -eq $Name) { Write-Host "The account of the helper: $owner"; return $true }
        Start-Sleep -Milliseconds 200
    }
    Write-Host "The account of the helper is $owner, and not $Name."
    return $false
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
Confirm-That (Wait-HelperOwner $env:USERNAME) 'The helper on the desktop has the wrong account.'

rundll32.exe user32.dll,LockWorkStation
Confirm-That (Wait-HelperOwner SYSTEM) 'The helper on the lock screen has the wrong account.'
Start-Sleep 3
Confirm-That ((Get-Picture lock-screen) -ne $desktop) 'The two pictures are equal.'

# Unlock the computer with the keyboard of the client: Ctrl+Alt+Delete, the password, Enter.
$password = "Un1ock-$(Get-Random)"
net user $env:USERNAME $password
& "$programs\sendkeys.exe" "127.0.0.1::$port" ffe3+ffe9+ffff wait=4000 "text=$password"
$null = Get-Picture password
& "$programs\sendkeys.exe" "127.0.0.1::$port" ff0d wait=2000
$unlocked = Wait-HelperOwner $env:USERNAME
$null = Get-Picture unlocked
Confirm-That $unlocked 'The computer is still locked.'

Get-Content "$settings\activity.log"
& "$programs\solidvnc-server.exe" --uninstall
Confirm-That ($LASTEXITCODE -eq 0) 'The service cannot be removed.'
Confirm-That (-not (Get-Service SolidVNCServer -ErrorAction SilentlyContinue)) 'The service is still there.'
Confirm-That (-not (Get-HelperOwner)) 'A helper still operates.'
Write-Host 'PASSED'
