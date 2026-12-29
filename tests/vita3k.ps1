# Runs the VPK in a separate copy of Vita3K (-T) until its report has the line -Until, and prints the report
param([string]$T, [string]$Until = 'No game: put', [int]$Seconds = 60, [string]$Shot = '')
$app="$T\pref\ux0\app\M1BENCH01"; $d="$T\pref\ux0\data\model1"; $b="$d\bench.txt"
Add-Type -AssemblyName System.IO.Compression.FileSystem
if(Test-Path $app){ Remove-Item -Recurse -Force $app }
if(Test-Path $b){ Remove-Item $b }
[IO.Compression.ZipFile]::ExtractToDirectory((Join-Path $PSScriptRoot '..\model1-vita.vpk'),$app)
$p=Start-Process "$T\Vita3K.exe" -ArgumentList '--frontend','sdl','-r','M1BENCH01' -WorkingDirectory $T -PassThru -RedirectStandardOutput "$T\out.txt" -RedirectStandardError "$T\err.txt"
$sw=[Diagnostics.Stopwatch]::StartNew()
while($sw.Elapsed.TotalSeconds -lt $Seconds -and -not $p.HasExited){ Start-Sleep -Milliseconds 500; if((Test-Path $b) -and (Select-String -Path $b -Pattern $Until -Quiet)){ break } }
"time $([int]$sw.Elapsed.TotalSeconds)s, exited by itself: $($p.HasExited)"
if($Shot -and -not $p.HasExited){   # only the emulator's own window
 Add-Type -AssemblyName System.Drawing
 Add-Type 'using System;using System.Runtime.InteropServices;public class W{[DllImport("user32.dll")]public static extern bool PrintWindow(IntPtr h,IntPtr d,uint f);[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out R r);public struct R{public int l,t,r,b;}}'
 Start-Sleep -Milliseconds 700; $p.Refresh(); $r=New-Object W+R; [void][W]::GetWindowRect($p.MainWindowHandle,[ref]$r)
 if($r.r -gt $r.l){ $i=New-Object Drawing.Bitmap ($r.r-$r.l),($r.b-$r.t); $g=[Drawing.Graphics]::FromImage($i); $h=$g.GetHdc(); [void][W]::PrintWindow($p.MainWindowHandle,$h,2); $g.ReleaseHdc($h); $i.Save($Shot) } }
if(-not $p.HasExited){ Stop-Process -Id $p.Id -Force; Start-Sleep -Milliseconds 300 }
Get-Content $b
'--- log.txt, what is not in the report'; $r=Get-Content $b; Get-Content "$d\log.txt" | Where-Object { $r -notcontains $_ } | Select-Object -Last 20
'--- emulator errors'; Get-Content "$T\out.txt" | Select-String '\|[EC]\|' | Select-Object -Last 8
