# VR frame cost on the test copy, CPU and GPU apart: a forced-render VR quick race (headset on the desk,
# NFS5_XR_FORCE_RENDER=1) in the 356 B Super 90 (door mirrors) against 7 opponents (the most: the worst case), accelerator held, measured for -Seconds:
#   cpu   game thread CPU time actually used per frame (GetThreadTimes: running only, waits not counted)
#   gpu   nfs5's GPU time per frame (Windows "GPU Engine\Running Time", every 3D engine of the process)
#   comp  vrcompositor's GPU time per frame (the same counter)
#   wait  the driver log's XR wait (frame time left over in xrWaitFrame)
# -Preview / -Enhanced: "Section.Key=Value;..." overrides for this run (restored afterwards).
#   vr_bench.ps1 -Label sides0 -Preview 'VR.ReflectionSides=0'
param([string]$Label = 'run', [int]$Seconds = 30, [string]$Preview = '', [string]$Enhanced = '', [int]$Repeat = 1)
$ErrorActionPreference = 'Stop'
$gameDir = $(if ($env:NFS5VR_GAME) { $env:NFS5VR_GAME } else { Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'testgame' }); $ctlPath = Join-Path $PSScriptRoot 'gamectl.ps1'
. "$gameDir\VR\ini.ps1"
function Ctl { & powershell -NoProfile -ExecutionPolicy Bypass -File $ctlPath @args | Out-Null }
function Click($x, $y) { $f = & powershell -NoProfile -ExecutionPolicy Bypass -File $ctlPath focus; if ("$f" -notmatch 'focused=True') { throw "game not in front: $f" }; Ctl click $x $y }
function GpuTime([int]$procId) {   # seconds of 3D engine running time so far
  $s = (Get-Counter "\GPU Engine(pid_$($procId)_*engtype_3D)\Running Time" -ErrorAction SilentlyContinue).CounterSamples
  if (-not $s) { return 0.0 }; return ($s | Measure-Object CookedValue -Sum).Sum / 1e7
}
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class ThreadCpu {
  [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, uint id);
  [DllImport("kernel32.dll")] static extern bool GetThreadTimes(IntPtr h, out long c, out long e, out long k, out long u);
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] static extern bool QueryThreadCycleTime(IntPtr h, out ulong cycles);
  [DllImport("kernel32.dll")] static extern IntPtr GetCurrentThread();
  // GetThreadTimes charges a thread only at clock ticks (badly under-counts a thread that blocks every frame);
  // cycle counts are exact: cycles per millisecond measured once by spinning this thread
  static double perMs = 0;
  public static double Ms(uint id) {
    if (perMs == 0) { ulong a, b; QueryThreadCycleTime(GetCurrentThread(), out a); var w = System.Diagnostics.Stopwatch.StartNew(); while (w.ElapsedMilliseconds < 300) { } QueryThreadCycleTime(GetCurrentThread(), out b); perMs = (b - a) / w.Elapsed.TotalMilliseconds; }
    IntPtr h = OpenThread(0x0800, false, id); if (h == IntPtr.Zero) return -1; ulong c; QueryThreadCycleTime(h, out c); CloseHandle(h); return c / perMs; }
}
"@
if (Get-Process nfs5 -ErrorAction SilentlyContinue) { throw 'nfs5 running' }
$saved = @()
function Apply($file, $spec) {
  foreach ($kv in ($spec -split ';' | Where-Object { $_ })) {
    $k, $v = $kv -split '=', 2; $sec, $key = $k -split '\.', 2
    $old = (Get-Content $file | Select-String "^$key=" | Select-Object -First 1); $script:saved += , @($file, $sec, $key, $(if ($old) { ($old.Line -split '=', 2)[1] } else { $null }))
    Set-IniValue $file $sec $key $v
  }
}
# the user's view: straight ahead; per-stage driver times on
Apply "$gameDir\NFS5VRPreview.ini" "VR.SimYaw=0;VR.SimPitch=0;$Preview"; Apply "$gameDir\nfs5_enhanced.ini" "Dx11.VrProfile=1;$Enhanced"
try {
  for ($r = 0; $r -lt $Repeat; $r++) {
    $env:NFS5_XR_FORCE_RENDER = '1'
    Start-Process -FilePath "$gameDir\NFS5 VR Launcher.exe" -ArgumentList '--vr' -WorkingDirectory $gameDir | Out-Null
    Start-Sleep -Seconds 15
    # player, quick race, car 356 B 1600 Super 90 from the dropdown, race
    Click 482 452; Start-Sleep -Seconds 3; Click 380 62; Start-Sleep -Seconds 3; Click 480 296; Start-Sleep -Seconds 4
    Click 400 62; Start-Sleep -Seconds 2; Click 300 173; Start-Sleep -Seconds 3; Click 744 144; Start-Sleep -Seconds 2; Click 667 272; Start-Sleep -Seconds 2; Click 520 526
    Start-Sleep -Seconds 11
    $hold = Start-Job { param($c, $ms) & powershell -NoProfile -ExecutionPolicy Bypass -File $c hold up $ms } -ArgumentList $ctlPath, (($Seconds + 14) * 1000)
    Start-Sleep -Seconds 8
    $game = Get-Process nfs5; $comp = Get-Process vrcompositor -ErrorAction SilentlyContinue | Select-Object -First 1
    $d = Get-ChildItem "$gameDir\VRLogs" -Directory -Filter "run_$($game.Id)_*" | Select-Object -First 1; $sf = (Get-ChildItem $d.FullName -Filter 'status_*.json').FullName
    $log = "$gameDir\Drivers\dx7\dx7z.log"; $start = (Get-Content $log).Count
    $tid = (Get-Content $sf -Raw | ConvertFrom-Json).thread
    $ids = @((Get-Process -Id $game.Id).Threads | ForEach-Object { [uint32]$_.Id })
    $thread = { $m = @{}; foreach ($i in $ids) { $m[$i] = [ThreadCpu]::Ms($i) }; $m }
    # one window for everything: the status (frames, written once a second) read right before the timers, both ends
    $a = Get-Content $sf -Raw | ConvertFrom-Json; $w0 = Get-Date; $c0 = (& $thread); $g0 = GpuTime $game.Id; $k0 = if ($comp) { GpuTime $comp.Id } else { 0 }
    Start-Sleep -Seconds $Seconds
    $b = Get-Content $sf -Raw | ConvertFrom-Json; $w1 = Get-Date; $c1 = (& $thread); $g1 = GpuTime $game.Id; $k1 = if ($comp) { GpuTime $comp.Id } else { 0 }
    $busiest = $ids | Sort-Object { $c1[$_] - $c0[$_] } -Descending | Select-Object -First 1
    $gameCpu = $c1[[uint32]$tid] - $c0[[uint32]$tid]; $topCpu = $c1[$busiest] - $c0[$busiest]
    $allCpu = 0.0; foreach ($i in $ids) { if ($c0[$i] -ge 0 -and $c1[$i] -ge 0) { $allCpu += $c1[$i] - $c0[$i] } }
    $frames = [double]($b.perf.modes[1].owners - $a.perf.modes[1].owners); $wall = ($w1 - $w0).TotalSeconds
    $lines = Get-Content $log | Select-Object -Skip $start
    $wait = @($lines | Select-String 'XR wait ([\d.]+)' | ForEach-Object { [double]$_.Matches[0].Groups[1].Value })
    $flush = @($lines | Select-String 'flush ([\d.]+)' | ForEach-Object { [double]$_.Matches[0].Groups[1].Value })
    $avg = { param($x) if ($x.Count) { ($x | Measure-Object -Average).Average } else { [double]::NaN } }
    "[{0}] fps {1,5:N1}  cpu {2,5:N2} ms (busiest {9,5:N2}, process {10,5:N2})  gpu {3,5:N2} ms  comp {4,5:N2} ms  wait {5,5:N2} ms  flush {6,5:N2} ms  ({7} frames, car {8})" -f $Label, ($frames / $wall), ($gameCpu / $frames), (($g1 - $g0) * 1000 / $frames), (($k1 - $k0) * 1000 / $frames), (& $avg $wait), (& $avg $flush), $frames, $b.car, ($topCpu / $frames), ($allCpu / $frames)
    Receive-Job $hold -Wait -AutoRemoveJob | Out-Null
    Stop-Process -Name nfs5 -Force -ErrorAction SilentlyContinue; Start-Sleep -Seconds 4
  }
} finally {
  Stop-Process -Name nfs5 -Force -ErrorAction SilentlyContinue; Start-Sleep -Seconds 2
  for ($i = $saved.Count - 1; $i -ge 0; $i--) { $s = $saved[$i]; if ($null -ne $s[3]) { Set-IniValue $s[0] $s[1] $s[2] $s[3] } }
}




