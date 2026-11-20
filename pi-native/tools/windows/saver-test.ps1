# Exercises ImageTunnel.scr like Windows does: /p <hwnd> into a small host window, and /s with
# synthetic mouse movement. Launches use CreateProcess directly (ShellExecute rewrites .scr args to /S).
# Usage: powershell -File saver-test.ps1 [-BuildDir <folder holding ImageTunnel.scr>]
param([string]$BuildDir = 'H:\imagetunnel-build')
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class W {
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
}
"@
$b = $BuildDir
New-Item -ItemType Directory -Force "$b\test" | Out-Null
function Launch($a) {
  $si = New-Object System.Diagnostics.ProcessStartInfo "$b\ImageTunnel.scr", $a
  $si.UseShellExecute = $false
  [System.Diagnostics.Process]::Start($si)
}

# ---- /p preview: a 320x240 host panel, like the control panel's monitor graphic
$form = New-Object System.Windows.Forms.Form
$form.Text = 'preview host'; $form.ClientSize = New-Object System.Drawing.Size 340, 260
$form.StartPosition = 'Manual'; $form.Location = New-Object System.Drawing.Point 100, 100
$panel = New-Object System.Windows.Forms.Panel
$panel.Location = New-Object System.Drawing.Point 10, 10; $panel.Size = New-Object System.Drawing.Size 320, 240
$form.Controls.Add($panel); $form.Show(); [System.Windows.Forms.Application]::DoEvents()
$p = Launch "/p $($panel.Handle.ToInt64())"
for ($i = 0; $i -lt 60; $i++) { Start-Sleep -Milliseconds 100; [System.Windows.Forms.Application]::DoEvents() }
$bmp = New-Object System.Drawing.Bitmap 340, 260
$g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($form.PointToScreen([System.Drawing.Point]::Empty), [System.Drawing.Point]::Empty, $bmp.Size)
$bmp.Save("$b\test\preview.png"); $g.Dispose(); $bmp.Dispose()
"preview running while host open: $(-not $p.HasExited)"
$form.Close(); $form.Dispose()
$exited = $p.WaitForExit(5000)
"preview exited after host closed: $exited"
if (-not $exited) { $p.Kill() }

# ---- /s: should keep running when idle, exit on mouse movement
$p = Launch '/s'
Start-Sleep -Seconds 5
"saver running after 5 s idle: $(-not $p.HasExited)"
$pt = New-Object W+POINT; [W]::GetCursorPos([ref]$pt) | Out-Null
for ($i = 1; $i -le 10; $i++) { [W]::SetCursorPos($pt.X + 5 * $i, $pt.Y + 3 * $i) | Out-Null; Start-Sleep -Milliseconds 30 }
$exited = $p.WaitForExit(3000)
"saver exited after mouse movement: $exited"
if (-not $exited) { $p.Kill() }
[W]::SetCursorPos($pt.X, $pt.Y) | Out-Null
