# Passive CPU/GPU log of a real VR session (nothing is sent to the game): waits for nfs5.exe from -GameDir, then every
# -Interval seconds writes one CSV row into that run's VRLogs folder (perf_monitor.csv), until the game exits.
#   raceFps    race frames per second (observer status: frames the camera was owned)
#   gameCpu    the game's busiest thread (its render thread), CPU ms per frame, exact cycle counts
#   procCpu    all of nfs5's threads, CPU ms per frame
#   gpuGame / gpuComp / gpuServer   3D-engine running time per frame of nfs5 / vrcompositor / vrserver
#   gpuAll     every process's 3D-engine time per frame (the whole GPU)
#   xrWait     the driver log's latest "XR wait" (the frame time left over)
#   lateFrames / p99   the driver log's latest frame-time line: frames longer than the display period, 99th percentile
#   topCpu     the processes using the most CPU over the interval (ms per frame)
param([string]$GameDir = $env:NFS5VR_PLAY, [int]$Interval = 5, [int]$WaitMinutes = 720)
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class Cycles {
  [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, uint id);
  [DllImport("kernel32.dll")] static extern bool QueryThreadCycleTime(IntPtr h, out ulong cycles);
  [DllImport("kernel32.dll")] static extern IntPtr GetCurrentThread();
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
  static double perMs = 0;
  public static double PerMs() {
    if (perMs == 0) { ulong a, b; QueryThreadCycleTime(GetCurrentThread(), out a); var w = System.Diagnostics.Stopwatch.StartNew(); while (w.ElapsedMilliseconds < 300) { } QueryThreadCycleTime(GetCurrentThread(), out b); perMs = (b - a) / w.Elapsed.TotalMilliseconds; }
    return perMs; }
  public static double Ms(uint id) { IntPtr h = OpenThread(0x0800, false, id); if (h == IntPtr.Zero) return -1; ulong c; QueryThreadCycleTime(h, out c); CloseHandle(h); return c / PerMs(); }
}
"@
[void][Cycles]::PerMs()
$deadline = (Get-Date).AddMinutes($WaitMinutes); $game = $null
while (-not $game -and (Get-Date) -lt $deadline) {
  $game = Get-Process nfs5 -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($GameDir, 'OrdinalIgnoreCase') } | Select-Object -First 1
  if (-not $game) { Start-Sleep -Seconds 5 }
}
if (-not $game) { 'no game started'; return }
Start-Sleep -Seconds 10
$run = Get-ChildItem "$GameDir\VRLogs" -Directory -Filter "run_$($game.Id)_*" | Select-Object -First 1
$out = Join-Path $run.FullName 'perf_monitor.csv'; $sf = Join-Path $run.FullName "status_$($game.Id).json"; $log = "$GameDir\Drivers\dx7\dx7z.log"
'time,raceFps,flipFps,gameCpu,procCpu,gpuGame,gpuComp,gpuServer,gpuAll,xrWait,lateFrames,p99,topCpu' | Set-Content $out
function Gpu { $m = @{}; foreach ($s in (Get-Counter '\GPU Engine(*engtype_3D)\Running Time' -ErrorAction SilentlyContinue).CounterSamples) { if ($s.InstanceName -match '^pid_(\d+)_') { $m[[int]$Matches[1]] += $s.CookedValue / 1e4 } }; $m }   # ms
function Threads { $m = @{}; foreach ($t in (Get-Process -Id $game.Id).Threads) { $m[[uint32]$t.Id] = [Cycles]::Ms([uint32]$t.Id) }; $m }
function Procs { $m = @{}; foreach ($p in Get-Process) { try { $m[$p.Id] = @($p.ProcessName, $p.TotalProcessorTime.TotalMilliseconds) } catch {} }; $m }
function Status { try { Get-Content $sf -Raw | ConvertFrom-Json } catch { $null } }
$comp = (Get-Process vrcompositor -ErrorAction SilentlyContinue | Select-Object -First 1).Id; $server = (Get-Process vrserver -ErrorAction SilentlyContinue | Select-Object -First 1).Id
$t0 = Threads; $g0 = Gpu; $p0 = Procs; $s0 = Status; $w0 = Get-Date
while (-not $game.HasExited) {
  Start-Sleep -Seconds $Interval
  if ($game.HasExited) { break }
  $t1 = Threads; $g1 = Gpu; $p1 = Procs; $s1 = Status; $w1 = Get-Date
  if ($s0 -and $s1) {
    $wall = ($w1 - $w0).TotalSeconds; $race = [double]($s1.perf.modes[1].owners - $s0.perf.modes[1].owners); $flips = [double]($s1.flips - $s0.flips)
    $frames = if ($race -gt 0) { $race } else { [Math]::Max($flips, 1) }
    $d = @{}; foreach ($k in $t1.Keys) { if ($t0.ContainsKey($k) -and $t0[$k] -ge 0 -and $t1[$k] -ge 0) { $d[$k] = $t1[$k] - $t0[$k] } }
    $top = ($d.Values | Measure-Object -Maximum).Maximum; $all = ($d.Values | Measure-Object -Sum).Sum
    $gd = { param($id) if ($id -and $g1.ContainsKey($id) -and $g0.ContainsKey($id)) { ($g1[$id] - $g0[$id]) / $frames } else { 0 } }
    $gAll = 0.0; foreach ($k in $g1.Keys) { if ($g0.ContainsKey($k)) { $gAll += $g1[$k] - $g0[$k] } }
    $cpuTop = @($p1.Keys | Where-Object { $p0.ContainsKey($_) } | ForEach-Object { [pscustomobject]@{ n = $p1[$_][0]; ms = ($p1[$_][1] - $p0[$_][1]) / $frames } } | Sort-Object ms -Descending | Select-Object -First 5 | ForEach-Object { '{0}:{1:N2}' -f $_.n, $_.ms }) -join ' '
    $tail = Get-Content $log -Tail 60; $wait = $tail | Select-String 'XR wait ([\d.]+)' | Select-Object -Last 1 | ForEach-Object { $_.Matches[0].Groups[1].Value }
    $ft = $tail | Select-String 'p99 ([\d.]+) .*\(([\d.]+)%\) over' | Select-Object -Last 1; $late = if ($ft) { $ft.Matches[0].Groups[2].Value + '%' } else { '' }; $p99 = if ($ft) { $ft.Matches[0].Groups[1].Value } else { '' }
    '{0:HH:mm:ss},{1:N1},{2:N1},{3:N2},{4:N2},{5:N2},{6:N2},{7:N2},{8:N2},{9},{10},{11},{12}' -f $w1, ($race / $wall), ($flips / $wall), ($top / $frames), ($all / $frames), (& $gd $game.Id), (& $gd $comp), (& $gd $server), ($gAll / $frames), $wait, $late, $p99, $cpuTop | Add-Content $out
  }
  $t0 = $t1; $g0 = $g1; $p0 = $p1; $s0 = $s1; $w0 = $w1
}
"session logged: $out"

