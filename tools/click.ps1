param(
    [int]$X, [int]$Y,
    [string]$Proc = "video_editor"
)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Mouse {
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
$p = Get-Process $Proc -ErrorAction SilentlyContinue
$r = New-Object Mouse+RECT
[Mouse]::GetWindowRect($p.MainWindowHandle, [ref]$r) | Out-Null
$sx = $r.Left + $X; $sy = $r.Top + $Y
[Mouse]::SetCursorPos($sx, $sy) | Out-Null
Start-Sleep -Milliseconds 60
[Mouse]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero)  # LEFTDOWN
Start-Sleep -Milliseconds 40
[Mouse]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)  # LEFTUP
Write-Output "clicked $sx,$sy"
