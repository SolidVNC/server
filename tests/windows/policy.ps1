# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
<#
.SYNOPSIS
  Lock the settings of the server with the Group Policy of Windows.
.DESCRIPTION
  The caller must be an administrator. The script changes the local Group
  Policy, thus use it only on a test machine.
.PARAMETER Programs
  The directory with solidvnc-server.exe.
#>
param([Parameter(Mandatory)] [string] $Programs)

$ErrorActionPreference = 'Stop'
$server = Join-Path (Resolve-Path $Programs).Path 'solidvnc-server.exe'
$store = "$env:SystemRoot\System32\GroupPolicy"
$key = 'Software\Policies\SolidVNC\Server'
$work = (New-Item -ItemType Directory -Force (Join-Path $env:TEMP 'solidvnc-policy')).FullName
$env:SOLIDVNC_CONFIG_DIR = $work

<#
.SYNOPSIS
  Stop with a message if a condition is not true.
.PARAMETER Good
  The condition.
.PARAMETER Message
  The message.
#>
function Confirm-That([bool] $Good, [string] $Message) {
    if ($Good) { return }
    Get-Content "$work\log" -ErrorAction SilentlyContinue | Out-Host
    Write-Host "FAILED: $Message"
    exit 1
}

<#
.SYNOPSIS
  Make the data of one policy, in the format of the file Registry.pol.
.PARAMETER Name
  The name of the setting.
.PARAMETER Value
  The value. An integer gets the type REG_DWORD, as in the Group Policy editor.
#>
function Get-PolicyEntry([string] $Name, $Value) {
    $text = [Text.Encoding]::Unicode
    $number = $Value -is [int]
    $data = if ($number) { [BitConverter]::GetBytes($Value) } else { $text.GetBytes("$Value`0") }
    $type = if ($number) { 4 } else { 1 }
    $text.GetBytes("[$key`0;$Name`0;") + [BitConverter]::GetBytes([int] $type) + $text.GetBytes(';') +
        [BitConverter]::GetBytes([int] $data.Length) + $text.GetBytes(';') + $data + $text.GetBytes(']')
}

<#
.SYNOPSIS
  Write the local Group Policy, and make Windows use it.
.PARAMETER Policies
  The policies of other programs, as the contents of Registry.pol.
.PARAMETER Values
  The policies of SolidVNC.
#>
function Set-Policy([byte[]] $Policies, [Collections.IDictionary] $Values) {
    $bytes = [Collections.Generic.List[byte]]::new($Policies)
    foreach ($name in $Values.Keys) { $bytes.AddRange([byte[]] (Get-PolicyEntry $name $Values[$name])) }
    New-Item -ItemType Directory -Force "$store\Machine" | Out-Null
    [IO.File]::WriteAllBytes("$store\Machine\Registry.pol", $bytes.ToArray())
    $script:version += 1
    # The two numbers are the registry extension of Windows, and its editor.
    "[General]`r`ngPCMachineExtensionNames=[{35378EAC-683F-11D2-A89A-00C04FBBCFA2}{D02B1F72-3407-48AE-BA88-E8213C6761F1}]`r`nVersion=$script:version" |
        Set-Content -Encoding ascii "$store\gpt.ini"
    gpupdate /target:computer /force | Out-Host
}

<#
.SYNOPSIS
  Wait until the state of the server has a line.
.PARAMETER Line
  The line.
#>
function Wait-State([string] $Line) {
    foreach ($i in 1..300) {
        $state = & $server --state 2>$null
        if ($state -contains $Line) { return }
        Start-Sleep -Milliseconds 200
    }
    $state | Out-Host
    Confirm-That $false "The state has no line `"$Line`"."
}

$file = "$store\Machine\Registry.pol"
$others = if (Test-Path $file) { [IO.File]::ReadAllBytes($file) } else { [byte[]] (0x50, 0x52, 0x65, 0x67, 1, 0, 0, 0) }
$version = 1000

# The editor and the report of Windows read these files.
& $server "--policy-files=$env:SystemRoot\PolicyDefinitions"
Confirm-That ($LASTEXITCODE -eq 0) 'The server does not write the files for the editor.'

Set-Policy $others ([ordered] @{ port = 5993; encryption = 'require-256'; notify = 'off' })
Get-ItemProperty "HKLM:\$key" | Format-List port, encryption, notify | Out-Host

# Windows finds the names of the policies only if the files for the editor are correct. The build machine with a
# client version of Windows does not permit this report, thus only the servers make it.
if ((Get-CimInstance Win32_OperatingSystem).ProductType -ne 1) {
    $report = "$work\report.xml"
    gpresult /scope computer /x $report /f | Out-Host
    Confirm-That (Test-Path $report) 'Windows does not make a report.'
    $text = Get-Content -Raw $report
    ([regex]::Matches($text, '(?s)<(\w+):Policy>.*?</\1:Policy>') | Where-Object Value -Match 'SolidVNC').Value | Out-Host
    foreach ($name in 'port', 'encryption', 'notify') {
        Confirm-That ($text -match "(?s):Name>$name</.{0,900}?SolidVNC Server</") "The report of Windows has no policy `"$name`"."
    }
}

$process = Start-Process $server '--port=5901' -PassThru -NoNewWindow -RedirectStandardOutput "$work\log"
try {
    Wait-State 'port = 5993'
    Wait-State 'encryption = require-256'
    $refused = & $server --change --encryption=optional 2>&1 | Out-String
    Confirm-That ($LASTEXITCODE -ne 0 -and $refused -match 'Your organization manages') "The user changed a locked setting. $refused"
    Set-Policy $others @{ port = 5994 }
    Wait-State 'port = 5994'
    Wait-State 'encryption = require'
} finally {
    Stop-Process $process
    Set-Policy $others @{}
}
Confirm-That (-not (Test-Path "HKLM:\$key") -or -not (Get-Item "HKLM:\$key").Property) 'Windows did not remove the policies.'
Write-Host 'PASSED'
