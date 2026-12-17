# VR frame cost on the test copy with the headset on the desk (NFS5_XR_FORCE_RENDER=1): quick race from the profile,
# parked on the grid for -Seconds, then the driver log's XR wait / CPU stage / GPU lines and the observer's mainMs.
# -Preview / -Enhanced: "Section.Key=Value;..." overrides for this run (restored afterwards).
param([string]$Label = 'run', [int]$Seconds = 25, [string]$Preview = '', [string]$Enhanced = '')
$ErrorActionPreference = 'Stop'
$gameDir = $(if ($env:NFS5VR_GAME) { $env:NFS5VR_GAME } else { Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'testgame' }); $ctlPath = Join-Path $PSScriptRoot 'gamectl.ps1'
. "$gameDir\VR\ini.ps1"
function Ctl { & powershell -NoProfile -ExecutionPolicy Bypass -File $ctlPath @args | Out-Null }
function Click($x, $y) { $f = & powershell -NoProfile -ExecutionPolicy Bypass -File $ctlPath focus; if ("$f" -notmatch 'focused=True') { throw "game not in front: $f" }; Ctl click $x $y }
if (Get-Process nfs5 -ErrorAction SilentlyContinue) { throw 'nfs5 running' }
$saved = @()
function Apply($file, $spec) {
  foreach ($kv in ($spec -split ';' | Where-Object { $_ })) {
    $k, $v = $kv -split '=', 2; $sec, $key = $k -split '\.', 2
    $old = (Get-Content $file | Select-String "^$key=" | Select-Object -First 1); $script:saved += , @($file, $sec, $key, $(if ($old) { ($old.Line -split '=', 2)[1] } else { $null }))
    Set-IniValue $file $sec $key $v
  }
}
Apply "$gameDir\NFS5VRPreview.ini" $Preview; Apply "$gameDir\nfs5_enhanced.ini" $Enhanced
try {
  $env:NFS5_XR_FORCE_RENDER = '1'
  Start-Process -FilePath "$gameDir\NFS5 VR Launcher.exe" -ArgumentList '--vr' -WorkingDirectory $gameDir | Out-Null
  Start-Sleep -Seconds 15
  Click 482 452; Start-Sleep -Seconds 3; Click 380 62; Start-Sleep -Seconds 3; Click 480 296; Start-Sleep -Seconds 4; Click 520 526
  Start-Sleep -Seconds 10
  $log = "$gameDir\Drivers\dx7\dx7z.log"; $start = (Get-Content $log).Count
  $d = Get-ChildItem "$gameDir\VRLogs" -Directory | Sort-Object LastWriteTime -Descending | Select-Object -First 1; $sf = (Get-ChildItem $d.FullName -Filter 'status_*.json').FullName
  $a = Get-Content $sf -Raw | ConvertFrom-Json; Start-Sleep -Seconds $Seconds; $b = Get-Content $sf -Raw | ConvertFrom-Json
  $ma = $a.perf.modes[1]; $mb = $b.perf.modes[1]; $n = $mb.owners - $ma.owners
  $lines = Get-Content $log | Select-Object -Skip $start
  $wait = $lines | Select-String 'XR wait ([\d.]+)' | ForEach-Object { [double]$_.Matches[0].Groups[1].Value }
  "[$Label] frames/s {0:N0}  mainMs {1:N2}  XR wait {2}" -f ($n / $Seconds), (($mb.mainMs * $mb.owners - $ma.mainMs * $ma.owners) / $n), (($wait | ForEach-Object { '{0:N2}' -f $_ }) -join ' ')
  $lines | Select-String 'driver CPU ms per frame|GPU ms per frame' | Select-Object -Last 2 | ForEach-Object { '   ' + $_.Line }
} finally {
  Stop-Process -Name nfs5 -Force -ErrorAction SilentlyContinue; Start-Sleep -Seconds 3
  for ($i = $saved.Count - 1; $i -ge 0; $i--) { $s = $saved[$i]; if ($null -ne $s[3]) { Set-IniValue $s[0] $s[1] $s[2] $s[3] } }
}
