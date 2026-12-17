# car_sweep.ps1 [-Only i,j] [-Start n]: every car and body style of car_jobs.json (quick race list rows: page, y) on the
# test copy in the desktop check mode, braked on the Cote d'Azur grid with the eye on the desktop: shots ahead, left,
# right, ahead-down, and the car's name from the status file. sweep_sheet.py <run dirs> <out.png> lays them out.
param([string]$Only = '', [int]$Start = 0, [string]$Out = "$env:TEMP\nfs5_sweep")
$Game = $(if ($env:NFS5VR_GAME) { $env:NFS5VR_GAME } else { Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'testgame' })
$jobs = Get-Content (Join-Path $PSScriptRoot 'car_jobs.json') -Raw | ConvertFrom-Json
New-Item -ItemType Directory -Force $Out | Out-Null
$idx = if ($Only) { $Only -split ',' | ForEach-Object { [int]$_ } } else { $Start..($jobs.Count - 1) }
foreach ($i in $idx) {
  $j = $jobs[$i]; $o = Join-Path $Out ('{0:D2}' -f $i)
  if (Get-Process -Name nfs5 -ErrorAction SilentlyContinue) { 'nfs5 running - stop'; break }
  $r = & (Join-Path $PSScriptRoot 'run_race.ps1') -Seconds 4 -Track 0 -Brake -CarScroll (6 * $j.page) -CarY $j.y -EyeWidth 1700 -EyeHeight 1734 -DesktopView -SnapshotOwner 0 -Drag '180,0;-360,0;180,0;0,90' -ShotWidth 1920 -Out $o 2>&1 | Select-Object -Last 1
  $d = (Get-ChildItem (Join-Path $Game 'VRLogs') -Directory | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
  $st = Get-Content (Get-ChildItem $d -Filter 'status_*.json' | Select-Object -First 1).FullName -Raw
  $car = $st -replace '(?s).*"car":"([^"]*)".*', '$1'
  $line = "{0:D2} | {1} | {2} | {3}" -f $i, $j.label, $car, $r
  $line; Add-Content "$Out\sweep.txt" $line
}
. (Join-Path $PSScriptRoot 'ini.ps1'); Set-IniValue (Join-Path $Game 'nfs5_enhanced.ini') 'Dx11' 'VrDesktopView' '0'
