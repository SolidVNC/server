# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
<#
.SYNOPSIS
  Start the settings window on a computer without a server, and let it install the service.
.DESCRIPTION
  The caller must be an administrator, thus Windows does not ask for the permission.
.PARAMETER Programs
  The directory with solidvnc-server.exe and solidvnc-server-window.exe.
.PARAMETER Pictures
  The directory that gets the screenshots.
#>
param([Parameter(Mandatory)] [string] $Programs,
      [Parameter(Mandatory)] [string] $Pictures)

$ErrorActionPreference = 'Stop'
$folder = (New-Item -ItemType Directory -Force $Pictures).FullName
$programs = (Resolve-Path $Programs).Path
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace Native -Name Window -MemberDefinition @'
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string type, string title);
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out System.Drawing.Rectangle area);
[DllImport("user32.dll")] public static extern IntPtr PostMessageW(IntPtr window, uint message, IntPtr first, IntPtr second);
'@ -ReferencedAssemblies System.Drawing.Primitives
$null = [Native.Window]::SetProcessDPIAware()

<#
.SYNOPSIS
  Stop with a message if a condition does not become true in 60 seconds.
.PARAMETER Condition
  The condition.
.PARAMETER Message
  The message.
#>
function Wait-For([scriptblock] $Condition, [string] $Message) {
    foreach ($i in 1..120) {
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 500
    }
    Save-Window 'SolidVNC Server' failure
    & "$programs\solidvnc-server.exe" --state | Out-Host
    Write-Host "FAILED: $Message"
    exit 1
}

<#
.SYNOPSIS
  Save a screenshot of a window, and write it to the log as text.
.PARAMETER Title
  The title of the window.
.PARAMETER Name
  The name of the file.
#>
function Save-Window([string] $Title, [string] $Name) {
    $window = [Native.Window]::FindWindowW([NullString]::Value, $Title)
    if ($window -eq 0) { Write-Host "There is no window with the title $Title."; return }
    # Put the window before all others. Keep its position and its size.
    $null = [Native.Window]::SetWindowPos($window, [IntPtr] -1, 0, 0, 0, 0, 3)
    Start-Sleep 1
    # The function gives the right and the bottom side in the places of the width and the height.
    $area = [Drawing.Rectangle]::Empty
    $null = [Native.Window]::GetWindowRect($window, [ref] $area)
    $bitmap = [Drawing.Bitmap]::new($area.Width - $area.X, $area.Height - $area.Y)
    [Drawing.Graphics]::FromImage($bitmap).CopyFromScreen($area.X, $area.Y, 0, 0, $bitmap.Size)
    $bitmap.Save("$folder\$Name.png", [Drawing.Imaging.ImageFormat]::Png)
    Write-Host "::group::$Name.png"
    Write-Host ([Convert]::ToBase64String([IO.File]::ReadAllBytes("$folder\$Name.png")))
    Write-Host '::endgroup::'
}

$process = Start-Process -PassThru "$programs\solidvnc-server-window.exe"
Wait-For { (& "$programs\solidvnc-server.exe" --state) -contains 'mode = service' } 'The window did not install the service.'
Wait-For { (& "$programs\solidvnc-server.exe" --state) -contains 'condition = ready' } 'The service is not ready.'
Start-Sleep 3
Save-Window 'SolidVNC Server' summary

# 32772 is the menu item for the settings. 0x111 is WM_COMMAND, and 0x10 is WM_CLOSE.
$null = [Native.Window]::PostMessageW([Native.Window]::FindWindowW([NullString]::Value, 'SolidVNC Server'), 0x111, 32772, 0)
Wait-For { [Native.Window]::FindWindowW([NullString]::Value, 'SolidVNC Server settings') -ne 0 } 'The settings did not open.'
Save-Window 'SolidVNC Server settings' settings
$null = [Native.Window]::PostMessageW([Native.Window]::FindWindowW([NullString]::Value, 'SolidVNC Server settings'), 0x10, 0, 0)
Start-Sleep 1

# The window goes to the taskbar, and continues to operate.
$null = [Native.Window]::PostMessageW([Native.Window]::FindWindowW([NullString]::Value, 'SolidVNC Server'), 0x10, 0, 0)
Start-Sleep 2
Wait-For { -not $process.HasExited } 'The window ended.'
Stop-Process $process

& "$programs\solidvnc-server.exe" --change --notify=off
Wait-For { Select-String -Quiet '^notify = off' "$env:ProgramData\SolidVNC\server.conf" } 'The service did not save the setting.'
& "$programs\solidvnc-server.exe" --uninstall
if ($LASTEXITCODE) { Write-Host 'FAILED: The service cannot be removed.'; exit 1 }
Write-Host 'PASSED'
