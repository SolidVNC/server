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
$env:PROBE_USER = $env:SOLIDVNC_TEST_USER
$env:PROBE_PASSWORD = $env:SOLIDVNC_TEST_PASSWORD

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
    Get-WinEvent -LogName Application -MaxEvents 200 | Where-Object ProviderName -EQ SolidVNCServer |
        ForEach-Object { $_.Properties.Value } | Out-Host
    Write-Host "FAILED: $Message"
    exit 1
}

<#
.SYNOPSIS
  Connect to the service until there is a picture with more than one color, and show a small copy in the log.
.PARAMETER Name
  The name of the picture.
.PARAMETER PermitOneColor
  Continue if the picture stays empty.
#>
function Get-Picture([string] $Name, [switch] $PermitOneColor) {
    $picture = "$folder\service-$Name.ppm"
    foreach ($i in 1..10) {
        & "$programs\vncprobe.exe" -b 256 -o $picture "127.0.0.1::$port" | Out-Host
        if ($LASTEXITCODE -eq 0) {
            $bytes = [IO.File]::ReadAllBytes($picture)
            $colors = [Collections.Generic.HashSet[int]]::new()
            for ($i = 20; $i + 2 -lt $bytes.Length; $i += 3 * 97) {
                [void] $colors.Add($bytes[$i] * 65536 + $bytes[$i + 1] * 256 + $bytes[$i + 2])
            }
            Write-Host "$Name`: $($colors.Count) colors, for example $('{0:x6}' -f @($colors)[0])"
            if ($colors.Count -gt 1) { break }
        }
        Start-Sleep 2
    }
    Confirm-That ($LASTEXITCODE -eq 0) "The client cannot connect ($Name)."
    Confirm-That ($PermitOneColor -or $colors.Count -gt 1) "The picture has only one color ($Name)."
    Show-Picture $bytes
    return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}

<#
.SYNOPSIS
  Write a picture of 1024 x 768 points to the log, with one character for each 8 x 16 points.
.PARAMETER Bytes
  The PPM file.
#>
function Show-Picture([byte[]] $Bytes) {
    $start = $Bytes.Length - 1024 * 768 * 3
    if ($start -lt 0) { return }
    foreach ($y in 0..47) {
        -join (0..127 | ForEach-Object {
            # Use the brightest of some points, because a text has thin lines.
            $light = 0
            foreach ($point in 0, 3, 6) {
                foreach ($row in 2, 6, 10, 14) {
                    $light = [Math]::Max($light, $Bytes[$start + (($y * 16 + $row) * 1024 + $_ * 8 + $point) * 3 + 1])
                }
            }
            ' .:-=+*#%@'[[int][Math]::Floor($light / 25.6)]
        }) | Out-Host
    }
}

<#
.SYNOPSIS
  Get the accounts of the helpers that operate now.
#>
function Get-HelperOwner {
    Get-CimInstance Win32_Process -Filter "Name = 'solidvnc-server.exe'" |
        Where-Object CommandLine -Like '*--helper*' |
        # A helper can end between the two calls.
        ForEach-Object { (Invoke-CimMethod -InputObject $_ -MethodName GetOwner -ErrorAction SilentlyContinue).User }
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

<#
.SYNOPSIS
  Write the sign-ins that Windows refused to the log. The events do not contain a password.
#>
function Show-RefusedLogon {
    Get-WinEvent -FilterHashtable @{ LogName = 'Security'; Id = 4625 } -MaxEvents 10 -ErrorAction SilentlyContinue |
        ForEach-Object {
            $data = @{}
            ([xml] $_.ToXml()).Event.EventData.Data | ForEach-Object { $data[$_.Name] = $_.'#text' }
            $names = 'TargetDomainName', 'TargetUserName', 'LogonType', 'Status', 'SubStatus',
                'AuthenticationPackageName', 'ProcessName'
            Write-Host "Refused at $($_.TimeCreated): $(($names | ForEach-Object { "$_=$($data[$_])" }) -join ' ')"
        }
}

# Record the sign-ins that Windows refuses. The number is the subcategory "Logon", in all languages.
auditpol /set '/subcategory:{0CCE9215-69AE-11D9-BED3-505054503030}' /failure:enable

# The build machine signs in automatically. This test changes the password, and then Windows would use the old one
# on the logon screen and show an error.
$winlogon = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon'
Write-Host "Windows signs in automatically: $((Get-ItemProperty $winlogon).AutoAdminLogon)"
Set-ItemProperty $winlogon AutoAdminLogon '0'

# The first installation makes the directory, and the second one replaces the service.
& "$programs\solidvnc-server.exe" --install
Confirm-That ($LASTEXITCODE -eq 0) 'The first installation does not work.'
"port = $port`npermissions = $env:PROBE_USER`:normal, $env:USERNAME`:normal" | Set-Content -Encoding ascii "$settings\server.conf"
& "$programs\solidvnc-server.exe" --install
Confirm-That ($LASTEXITCODE -eq 0) 'The second installation does not work.'

$rights = icacls "$settings\server.key" | Out-String
Write-Host $rights
Confirm-That (($rights -split "`n" | Select-String ':\(').Count -eq 2) 'Other users can read the secret key.'

$desktop = Get-Picture desktop
$pointer = & "$programs\sendkeys.exe" "127.0.0.1::$port" move=500,400 wait=1000 pointer
$pointer | Out-Host
Confirm-That (($pointer -join '') -match '#|o\.') 'The client did not get the shape of the pointer.'
Confirm-That (Wait-HelperOwner $env:USERNAME) 'The helper on the desktop has the wrong account.'

$bytes = [byte[]]::new(3000000)
[Random]::new().NextBytes($bytes)
$file = Join-Path $env:TEMP 'solidvnc-test.bin'
[IO.File]::WriteAllBytes($file, $bytes)
& "$programs\sendkeys.exe" "127.0.0.1::$port" "send=$file" files=1 | Out-Host
$received = Join-Path $env:USERPROFILE 'Downloads\solidvnc-test.bin'
Confirm-That (Test-Path $received) 'The user does not have the file.'
Confirm-That ((Get-FileHash $received).Hash -eq (Get-FileHash $file).Hash) 'The file is different.'

# Print on the printer of the client, as a PDF file and as pictures.
foreach ($format in 'pdf', 'images') {
    $log = Join-Path $env:TEMP "solidvnc-print-$format.txt"
    $start = Get-Date
    $client = Start-Process "$programs\sendkeys.exe" "127.0.0.1::$port", "printer=$format", 'files=1' -NoNewWindow -PassThru -RedirectStandardOutput $log
    foreach ($i in 1..450) {
        $printer = Get-Printer | Where-Object Name -EQ 'Test Printer (SolidVNC)'
        if ($printer) { break }
        Start-Sleep -Milliseconds 200
    }
    Write-Host "Windows needed $(((Get-Date) - $start).TotalSeconds) seconds for the printer."
    $printer | Format-List Name, DriverName, PortName, Comment, PrinterStatus | Out-Host
    if ($null -eq $printer) {
        # Show why Windows did not make the printer.
        Get-PrinterPort | Format-Table Name, Description | Out-Host
        Get-PnpDevice -Class Printer, PrintQueue -ErrorAction SilentlyContinue | Format-Table Status, FriendlyName, InstanceId | Out-Host
        Get-WinEvent -LogName 'Microsoft-Windows-PrintService/Admin' -MaxEvents 10 -ErrorAction SilentlyContinue |
            Format-List TimeCreated, Id, Message | Out-Host
    }
    Confirm-That ($null -ne $printer) 'The user does not add a printer.'
    # Windows shows the printer a short time before the driver gives its settings. No program can print before that.
    Add-Type -AssemblyName System.Drawing
    foreach ($i in 1..150) {
        $printerSettings = [System.Drawing.Printing.PrinterSettings]@{ PrinterName = $printer.Name }
        if ($printerSettings.IsValid) { break }
        Start-Sleep -Milliseconds 200
    }
    Write-Host "Windows needed $(((Get-Date) - $start).TotalSeconds) seconds for the settings of the printer."
    Confirm-That $printerSettings.IsValid 'The settings of the printer are not valid.'
    'The first line of the document' | Out-Printer -Name $printer.Name
    $client.WaitForExit()
    Get-PrintJob -PrinterName $printer.Name -ErrorAction SilentlyContinue | Format-List Id, DocumentName, JobStatus | Out-Host
    $text = Get-Content $log
    $text | Out-Host
    Confirm-That (($text -join "`n") -match '(?m)^print .*(pdf|images), 1 copies') "The client did not get the document ($format)."
    # The server removes the printer after the client left.
    foreach ($i in 1..150) {
        $printer = Get-Printer | Where-Object Name -EQ 'Test Printer (SolidVNC)'
        if ($null -eq $printer) { break }
        Start-Sleep -Milliseconds 200
    }
    Confirm-That ($null -eq $printer) 'The printer stays after the user left.'
    foreach ($i in 1..25) {
        $ports = @(Get-PrinterPort | Where-Object Name -Like 'WSD*')
        if ($ports.Count -eq 0) { break }
        Start-Sleep -Milliseconds 200
    }
    Confirm-That ($ports.Count -eq 0) "The port $($ports.Name) stays after the user left."
}
Confirm-That (($text -join "`n") -match 'not empty') 'The page images are empty.'

rundll32.exe user32.dll,LockWorkStation
Confirm-That (Wait-HelperOwner SYSTEM) 'The helper on the lock screen has the wrong account.'
Start-Sleep 3
Confirm-That ((Get-Picture lock-screen) -ne $desktop) 'The two pictures are equal.'

# Unlock the computer with the keyboard of the client: Ctrl+Alt+Delete, the password, Enter.
# If Windows did not complete the lock at that time, it shows a menu, and Enter locks the computer. Thus try again.
$password = "Un1ock-$(Get-Random)"
net user $env:USERNAME $password
foreach ($attempt in 1..3) {
    & "$programs\sendkeys.exe" "127.0.0.1::$port" ffe3+ffe9+ffff wait=12000 "text=$password"
    $null = Get-Picture password -PermitOneColor
    & "$programs\sendkeys.exe" "127.0.0.1::$port" ff0d wait=2000
    $unlocked = Wait-HelperOwner $env:USERNAME
    if ($unlocked) { break }
}
$null = Get-Picture unlocked -PermitOneColor
Confirm-That $unlocked 'The keyboard of the client did not unlock the computer.'

# The user of the computer connects. The service must unlock the computer without the keyboard.
if (Test-Path "$programs\solidvnc-logon.dll") {
    rundll32.exe user32.dll,LockWorkStation
    Confirm-That (Wait-HelperOwner SYSTEM) 'The computer is not locked.'
    Start-Sleep 3
    # Leave a message about an incorrect password on the screen. The service must continue in spite of it.
    & "$programs\sendkeys.exe" "127.0.0.1::$port" ffe3+ffe9+ffff wait=5000 text=incorrect ff0d wait=3000
    $null = Get-Picture refused -PermitOneColor
    $env:PROBE_USER = $env:USERNAME
    $env:PROBE_PASSWORD = $password
    & "$programs\sendkeys.exe" "127.0.0.1::$port" wait=20000
    $unlocked = Wait-HelperOwner $env:USERNAME
    $null = Get-Picture signed-in -PermitOneColor
    if (-not $unlocked) { Show-RefusedLogon }
    Confirm-That $unlocked 'The service did not unlock the computer.'
}

Get-Content "$settings\activity.log"
& "$programs\solidvnc-server.exe" --uninstall
Confirm-That ($LASTEXITCODE -eq 0) 'The service cannot be removed.'
Confirm-That (-not (Get-Service SolidVNCServer -ErrorAction SilentlyContinue)) 'The service is still there.'
Confirm-That (-not (Get-HelperOwner)) 'A helper still operates.'
Write-Host 'PASSED'
