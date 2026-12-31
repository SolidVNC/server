# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
<#
.SYNOPSIS
  Start a program as SYSTEM in the session that uses the monitor.
.DESCRIPTION
  This is what the server service must do for its helper. Start this script
  as SYSTEM.
.PARAMETER Command
  The path of the program.
#>
param([Parameter(Mandatory)] [string] $Command)

Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;

/// <summary>Starts programs in a different session.</summary>
public static class SessionStarter {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct StartupInfo {
        public int Size; public string Reserved, Desktop, Title;
        public int X, Y, Width, Height, CharsX, CharsY, Fill, Flags;
        public short Show, ReservedSize; public IntPtr Reserved2, Input, Output, Error;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct ProcessInfo { public IntPtr Process, Thread; public int ProcessId, ThreadId; }

    [DllImport("kernel32")] static extern uint WTSGetActiveConsoleSessionId();
    [DllImport("kernel32")] static extern IntPtr GetCurrentProcess();
    [DllImport("advapi32", SetLastError = true)] static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("advapi32", SetLastError = true)] static extern bool DuplicateTokenEx(IntPtr token, uint access, IntPtr security, int level, int type, out IntPtr copy);
    [DllImport("advapi32", SetLastError = true)] static extern bool SetTokenInformation(IntPtr token, int kind, ref uint value, int size);
    [DllImport("advapi32", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CreateProcessAsUser(IntPtr token, string program, string command, IntPtr processSecurity, IntPtr threadSecurity,
        bool inherit, uint flags, IntPtr environment, string directory, ref StartupInfo startup, out ProcessInfo process);

    /// <summary>Press Ctrl+Alt+Delete. The policy SoftwareSASGeneration must permit it.</summary>
    /// <param name="asUser">False for a service.</param>
    [DllImport("sas")] public static extern void SendSAS(bool asUser);

    /// <summary>Stop with the last Windows error if a function did not work.</summary>
    /// <param name="good">The result of the function.</param>
    static void Check(bool good) { if (!good) throw new Win32Exception(); }

    /// <summary>Start a program with a copy of the token of this process.</summary>
    /// <param name="command">The path of the program.</param>
    public static void Start(string command) {
        const uint AllAccess = 0xF01FF;
        const int SessionId = 12, Impersonation = 2, Primary = 1;
        IntPtr token, copy;
        Check(OpenProcessToken(GetCurrentProcess(), AllAccess, out token));
        Check(DuplicateTokenEx(token, AllAccess, IntPtr.Zero, Impersonation, Primary, out copy));
        uint session = WTSGetActiveConsoleSessionId();
        Check(SetTokenInformation(copy, SessionId, ref session, 4));
        var startup = new StartupInfo { Desktop = @"winsta0\winlogon" };
        startup.Size = Marshal.SizeOf(startup);
        ProcessInfo process;
        Check(CreateProcessAsUser(copy, null, "cmd.exe /c \"" + command + "\"", IntPtr.Zero, IntPtr.Zero, false, 0x08000000,
            IntPtr.Zero, null, ref startup, out process));
    }
}
'@
# This opens the sign-in fields. The helper itself cannot do this.
try { [SessionStarter]::SendSAS($false) } catch { }
Start-Sleep 12
[SessionStarter]::Start($Command)
