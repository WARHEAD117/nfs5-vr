# Unattended test race on the test copy (<work>\testgame, or -GameDir): launch, quick race with the remembered settings,
# race for -Seconds, then exit to Windows. Screenshots of each checkpoint go to -Out.
# Menu clicks are in 960-wide screenshot coordinates (gamectl.ps1 scales by 4 for 3840x2160).
#   -PauseShots N : after the race, press Esc and take N screenshots 0.5 s apart (menu layout probe)
#   -DetachFirst  : press F8 (preview detach) before opening the pause menu
#   -NoPreview    : run without the VR preview (preview.enabled hidden for this run)
param([string]$GameDir = $(if ($env:NFS5VR_GAME) { $env:NFS5VR_GAME } else { Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'testgame' }), [int]$Seconds = 25, [string]$Out = "$env:TEMP\nfs5_run", [switch]$Throttle, [int]$PauseShots = 0, [switch]$DetachFirst, [switch]$NoPreview, [string]$Keys = '', [int]$Burst = 0, [int]$Track = -1, [string]$HoldAfterKeys = '', [int]$HoldMs = 6000, [int]$AfterKeysSeconds = 0, [int]$SnapshotOwner = 400, [int]$Car = -1, [int]$CarScroll = 0, [int]$EyeWidth = 768, [int]$EyeHeight = 576, [string]$Drag = '', [switch]$Brake, [switch]$ThrottleThrough, [int]$ShotWidth = 960, [double]$CarY = -1, [switch]$DesktopView, [double]$Yaw = 0, [double]$Pitch = 0, [string]$ExpectCar = '', [int]$ListShots = 0, [double]$HeadX = 0, [double]$HeadY = 0, [double]$HeadZ = 0, [switch]$FootBrake, [string]$IntroKey = '', [int]$IntroAfter = 8, [int]$IntroPresses = 3, [string]$SetupClicks = '', [int]$Mode = 2)
$ErrorActionPreference = 'Stop'
$G = Join-Path $PSScriptRoot 'gamectl.ps1'
# gamectl refuses every input when the game is not in front (exit 1): the run stops then instead of going on blind.
function Ctl { & powershell -NoProfile -ExecutionPolicy Bypass -File $G @args | Out-Null; if ($LASTEXITCODE) { throw "gamectl $($args -join ' '): refused, the game is not in front" } }
function Shot([string]$name) { Ctl shot (Join-Path $Out "$name.png") $ShotWidth }   # -ShotWidth 3840: full-size shots
function Status {
  # only the newest run folders: a recursive search of a large VRLogs outlasts the race-start deadline
  $s = Get-ChildItem (Join-Path $GameDir 'VRLogs') -Directory | Sort-Object LastWriteTime -Descending | Select-Object -First 3 |
    ForEach-Object { Get-ChildItem $_.FullName -Filter "status_$($game.Id).json" -ErrorAction SilentlyContinue } | Select-Object -First 1
  if ($s) { Get-Content $s.FullName -Raw | ConvertFrom-Json } }
New-Item -ItemType Directory -Force $Out | Out-Null
if (Get-Process -Name nfs5 -ErrorAction SilentlyContinue) { throw 'nfs5 is already running' }
# Desktop test mode with one snapshot, whatever the VR launcher left in the INI.
. (Join-Path $PSScriptRoot 'ini.ps1')
$preview = Join-Path $GameDir 'NFS5VRPreview.ini'; $enhanced = Join-Path $GameDir 'nfs5_enhanced.ini'
Set-IniValue $preview 'Preview' 'Mode' "$Mode"   # -Mode 3: the flat game with the observer (as the launcher's flat button)
Set-IniValue $preview 'Preview' 'AutoArm' '1'
Set-IniValue $preview 'Preview' 'MouseLook' $(if ($Drag) { '1' } else { '0' })
Set-IniValue $preview 'Preview' 'EyeWidth' "$EyeWidth"
Set-IniValue $preview 'Preview' 'EyeHeight' "$EyeHeight"
Set-IniValue $enhanced 'Dx11' 'VrDesktopView' $(if ($DesktopView) { '1' } else { '0' })   # -DesktopView: the eye on the desktop window
Set-IniValue $preview 'Preview' 'SnapshotOwner' "$SnapshotOwner"
# -Yaw / -Pitch: where the simulated head looks (degrees from straight ahead; yaw + left, pitch + up), written on every run
# so no earlier run's or experiment's value decides the view (a stale SimYaw=40 once turned every "ahead" shot 40 deg left).
Set-IniValue $preview 'VR' 'SimYaw' "$Yaw"
Set-IniValue $preview 'VR' 'SimPitch' "$Pitch"
# -HeadX / -HeadY / -HeadZ: where the simulated head sits (metres from the seat; x right, y up, z back), also written every run
Set-IniValue $preview 'VR' 'SimHeadX' "$HeadX"
Set-IniValue $preview 'VR' 'SimHeadY' "$HeadY"
Set-IniValue $preview 'VR' 'SimHeadZ' "$HeadZ"
Set-IniValue $preview 'VR' 'SimMotion' '0'
Set-IniValue (Join-Path $GameDir 'nfs5.ini') 'NFS5' 'NoMovies' '1'   # the menu clicks expect the menu, not the intro movies

$enabled = Join-Path $GameDir 'preview.enabled'
if ($NoPreview -and (Test-Path $enabled)) { Rename-Item $enabled 'preview.enabled.off' }
elseif (-not $NoPreview -and -not (Test-Path $enabled) -and (Test-Path "$enabled.off")) { Rename-Item "$enabled.off" 'preview.enabled' }   # after a flat launch
$game = Start-Process -FilePath (Join-Path $GameDir 'nfs5.exe') -WorkingDirectory $GameDir -PassThru
try {
  Start-Sleep -Seconds 12; Ctl focus; Shot '01_menu'
  Ctl click 482 452; Start-Sleep -Seconds 3        # user dialog: continue (harmless if absent)
  Ctl click 380 62; Start-Sleep -Seconds 3         # singleplayer
  Ctl click 480 296; Start-Sleep -Seconds 4        # quick race
  # -ListShots n: no race; the car list from its top, n shots list_00.. eight rows apart (list row of a car = 8 * shot +
  # row on screen; rows at y = 81 + 15.7 * row, 960 wide), to rebuild car_jobs.json when the test copy's list changes.
  if ($ListShots -gt 0) {
    Ctl click 380 62; Start-Sleep -Seconds 2; Ctl clickn 463 82 110 90
    for ($k = 0; $k -lt $ListShots; $k++) { Start-Sleep -Milliseconds 600; Ctl shot (Join-Path $Out ('list_{0:D2}.png' -f $k)) 1920; Ctl clickn 463 245 8 250 }
    Stop-Process -Id $game.Id -Force; $game.WaitForExit(10000) | Out-Null; Write-Output "list ok: $ListShots shots"; return }
  # -Track 0..3: Cote d'Azur, Pyrenees, Normandie, Monte Carlo Circuit 3 (location dropdown rows)
  if ($Track -ge 0) { Ctl click 640 62; Start-Sleep -Seconds 2; Shot '02b_tracks'; Ctl click 560 (81 + 15.7 * $Track); Start-Sleep -Seconds 3 }
  # -Car n: car dropdown row n (rows like the location list), or -CarY: the row at that y (960 wide); 02a_cars shows the open list
  if ($CarY -lt 0 -and $Car -ge 0) { $CarY = 81 + 15.7 * $Car }
  # The list opens scrolled to the car chosen last: it goes to its top first, so -CarScroll counts rows from the first car
  # (list row = CarScroll + row on screen) whatever was chosen before.
  if ($CarY -ge 0) { Ctl click 380 62; Start-Sleep -Seconds 2; Ctl clickn 463 82 110 90
    for ($i = 0; $i -lt $CarScroll; $i++) { Ctl click 463 245; Start-Sleep -Milliseconds 300 }; Shot '02a_cars'; Ctl click 380 $CarY; Start-Sleep -Seconds 4 }
  Shot '02_quickrace'
  # -SetupClicks '636,90;400,300': clicks on the quick race screen before RACE (960-wide coordinates), 1.5 s apart, a shot
  # after each (setup_00, ...): track options such as mirror mode (location setup...)
  $n = 0; foreach ($c in ($SetupClicks -split ';' | Where-Object { $_ })) { $xy = $c.Split(','); Ctl click ([double]$xy[0]) ([double]$xy[1]); Start-Sleep -Milliseconds 1500; Shot ('setup_{0:D2}' -f $n++) }
  Ctl click 520 526                                # RACE
  # -IntroKey enter: that key pressed -IntroPresses times (3), 0.7 s apart, from -IntroAfter seconds after RACE (skipping the fly-by)
  if ($IntroKey) { Start-Sleep -Seconds $IntroAfter; for ($i = 0; $i -lt $IntroPresses; $i++) { Ctl focus; Ctl key $IntroKey; Start-Sleep -Milliseconds 700 } }
  if ($NoPreview -or $Mode -eq 3) { Start-Sleep -Seconds 20; $owners = 1 } else {   # no eyes in the flat game: no owners to wait for
    $deadline = (Get-Date).AddSeconds(60); $owners = 0
    while ((Get-Date) -lt $deadline) { Start-Sleep -Seconds 2; $st = Status; if ($st -and $st.owners -gt 0) { $owners = $st.owners; break } }
  }
  if (-not $owners) { Shot '03_no_race'; throw 'race did not start (no preview owners)' }
  if ($ExpectCar -and $st.car -and $st.car -ne $ExpectCar) { throw "wrong car: '$($st.car)', expected '$ExpectCar'" }   # at once, not after the run
  Shot '03_race'
  if ($Brake) { Ctl focus; Ctl press space }   # -Brake: handbrake held through the run (the car stays still)
  if ($FootBrake) { Ctl focus; Ctl press down }   # -FootBrake: the brake pedal held too (brake lights; with -Brake the car stays still)
  # -ThrottleThrough: throttle held from the start through the keys (screenshots while following the field)
  if ($ThrottleThrough) { Ctl focus; Ctl press up; Start-Sleep -Seconds $Seconds } elseif ($Throttle) { Write-Output (& powershell -NoProfile -ExecutionPolicy Bypass -File $G focus); Ctl hold up ([int]($Seconds * 1000)) } else { Start-Sleep -Seconds $Seconds }
  Shot '04_end'
  # -Drag '400,0;0,-200,shift': right-button drags (mouse look, -Drag turns MouseLook on) before the keys
  # (a screenshot after each: drag_00, drag_01, ...)
  $n = 0; foreach ($dr in ($Drag -split ';' | Where-Object { $_ })) { $p = $dr.Split(','); Ctl focus; Ctl rdrag " $($p[0]),$($p[1])" $(if ($p.Count -gt 2) { $p[2] } else { '' }); Start-Sleep -Milliseconds 500; Shot ('drag_{0:D2}' -f $n++) }
  # -Keys 'c,c,c': press each key 2.5 s apart during the race, screenshot after each
  $k = 0; foreach ($key in ($Keys -split ',' | Where-Object { $_ })) { Ctl focus; Ctl key $key; Start-Sleep -Milliseconds 2500; $k++; Shot ('key_{0:D2}_{1}' -f $k, $key) }
  # -HoldAfterKeys 'down,left;right': hold each ;-separated group (keys pressed together) for -HoldMs
  if ($AfterKeysSeconds) { Start-Sleep -Seconds $AfterKeysSeconds }   # -AfterKeysSeconds: keep racing after -Keys
  if ($HoldAfterKeys) { Ctl focus; foreach ($grp in $HoldAfterKeys.Split(";")) { Ctl holdmany $grp $HoldMs } }
  for ($i = 0; $i -lt $Burst; $i++) { Shot ('burst_{0:D2}' -f $i) }   # -Burst N: back-to-back screenshots (flicker checks)
  if ($Brake) { Ctl release space }
  if ($FootBrake) { Ctl release down }
  if ($ThrottleThrough) { Ctl release up }
  if ($PauseShots -gt 0) {
    Ctl focus; if ($DetachFirst) { Ctl key f8; Start-Sleep -Seconds 2 }
    Ctl key esc; Start-Sleep -Milliseconds 500
    for ($i = 0; $i -lt $PauseShots; $i++) { Shot ('pause_{0:D2}' -f $i); Start-Sleep -Milliseconds 500 }
  }
  # F8 detaches the preview (restores camera/FOV/near and writes final status) before exiting.
  Ctl focus; Ctl key f8; Start-Sleep -Seconds 2
  $st = Status
  if ($ExpectCar -and $st.car -ne $ExpectCar) { throw "wrong car: '$($st.car)', expected '$ExpectCar'" }   # -ExpectCar: the status file's car name
  $drops = if ($st.drops) { ($st.drops.PSObject.Properties | ForEach-Object { "$($_.Name)=$($_.Value)" }) -join "; " } else { "" }
  Write-Output "race ok: owners=$($st.owners) reason=$($st.reason) dropped=[$drops] preloadWait=$($st.preloadWait -join ',')"
  # The in-race pause menu changes layout between frames (see find_buttons.py for clicking by
  # order), so menu exits are unreliable; the preview is already detached, so close the test copy.
  Stop-Process -Id $game.Id -Force; $game.WaitForExit(10000) | Out-Null
} catch {
  Write-Output "FAILED: $_"
  if (-not $game.HasExited) { Stop-Process -Id $game.Id -Force; Write-Output 'game force-closed' }
  exit 1
} finally {
  # Keys the run holds down come up whatever stopped it (release is never refused).
  if ($Brake) { & powershell -NoProfile -ExecutionPolicy Bypass -File $G release space | Out-Null }
  if ($ThrottleThrough) { & powershell -NoProfile -ExecutionPolicy Bypass -File $G release up | Out-Null }
  if ($FootBrake) { & powershell -NoProfile -ExecutionPolicy Bypass -File $G release down | Out-Null }
  if ($NoPreview -and (Test-Path "$enabled.off")) { Rename-Item "$enabled.off" 'preview.enabled' }
}
