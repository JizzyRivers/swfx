# SPDX-License-Identifier: GPL-3.0-only
param(
    [string]$Iso = "$PSScriptRoot\..\out\Release\XISO\SwfX.iso",
    [string]$At = "8,14,20",
    [string]$OutPrefix = "$PSScriptRoot\..\test\xemu",
    [string]$Xemu = "D:\xemu\xemu.exe",
    [string]$Config = ""
)
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public class Win {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
}
"@
[Win]::SetProcessDPIAware() | Out-Null
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath $Xemu -ArgumentList (@("-dvd_path", $Iso) + $(if ($Config) { @("-config_path", $Config) } else { @() })) -WorkingDirectory (Split-Path $Xemu) -PassThru
$log = "$OutPrefix.log"; "start pid $($p.Id)" | Out-File $log
$t0 = Get-Date
foreach ($sec in ($At -split "," | ForEach-Object { [int]$_ })) {
    $wait = $sec - ((Get-Date) - $t0).TotalSeconds
    if ($wait -gt 0) { Start-Sleep -Milliseconds ([int]($wait * 1000)) }
    "tick ${sec}" | Out-File $log -Append
    $p.Refresh()
    $h = $p.MainWindowHandle
    if ($h -eq [IntPtr]::Zero) { "no window at ${sec}s" | Out-File $log -Append; continue }
    $r = New-Object Win+RECT; [Win]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.R - $r.L; $hh = $r.B - $r.T
    $bmp = New-Object System.Drawing.Bitmap $w, $hh
    $g = [System.Drawing.Graphics]::FromImage($bmp); $dc = $g.GetHdc()
    [Win]::PrintWindow($h, $dc, 2) | Out-Null
    $g.ReleaseHdc($dc); $g.Dispose()
    "printed" | Out-File $log -Append
    $f = "${OutPrefix}_${sec}.png"; $bmp.Save($f, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    "saved $f (${w}x${hh})" | Out-File $log -Append
}
$p.CloseMainWindow() | Out-Null; Start-Sleep -Seconds 6
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
