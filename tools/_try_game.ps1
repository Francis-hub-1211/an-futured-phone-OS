$ErrorActionPreference = "Continue"
Set-Location "C:\Users\Admin\.config\freebuff-desktop\local-projects\21fc50fe-59be-400a-8137-1d35c8e77bd5\MasstelOS"

$exe = (Resolve-Path "build\j2merun.exe").Path
$jar = (Resolve-Path "sdcard\games\3DAdventure.jar").Path

$p = Start-Process -FilePath $exe -ArgumentList @("`"$jar`"", "--scale", "2") `
     -WorkingDirectory (Get-Location).Path -PassThru `
     -RedirectStandardError "build\adventure.log" -RedirectStandardOutput "build\adventure.out"

Write-Output "pid=$($p.Id) started"
Start-Sleep -Seconds 10

if ($p.HasExited) {
    Write-Output "EXITED early with code $($p.ExitCode)"
} else {
    Write-Output "still running after 10s"
}

# Screenshot the game window (find by process MainWindowHandle)
$p.Refresh()
$h = $p.MainWindowHandle
Write-Output "hwnd=$h title='$($p.MainWindowTitle)'"

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
if ($h -ne [IntPtr]::Zero) {
    [W]::SetForegroundWindow($h) | Out-Null
    Start-Sleep -Milliseconds 400
    $r = New-Object W+RECT
    [W]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.Right - $r.Left
    $ht = $r.Bottom - $r.Top
    Write-Output "window ${w}x${ht} at $($r.Left),$($r.Top)"
    if ($w -gt 0 -and $ht -gt 0) {
        $bmp = New-Object System.Drawing.Bitmap $w, $ht
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
        $bmp.Save("build\adventure_shot.png", [System.Drawing.Imaging.ImageFormat]::Png)
        $g.Dispose(); $bmp.Dispose()
        Write-Output "saved build\adventure_shot.png"
    }
}

if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force; Write-Output "killed" }
Write-Output "--- stderr tail ---"
if (Test-Path "build\adventure.log") { Get-Content "build\adventure.log" -Tail 40 }
