# Build the driver (dx7z.dll) and the observer (LiveNative.asi), then install them into a game copy.
#   build_deploy.ps1            -> the test copy (<work>\testgame, or the environment variable NFS5VR_GAME; see paths.py)
#   build_deploy.ps1 -Play      -> the play copy (-PlayDir, or the environment variable NFS5VR_PLAY)
#   build_deploy.ps1 -NoBuild   install what is already built
# Settings files and markers the game copy lacks come from tools\game_copy; those it has are left alone.
# prepare_game.py has to be run once on the game copy before (car models and the tables the build includes).
# DesktopHUD.asi (built separately by desktop_hud\build_validate_hud.py) is installed too when built.
# The launcher (NFS5 VR Launcher.exe, launcher\build.py) is the play copy's only way in; the test copy keeps the .cmd launchers
# (desktop test / check modes) and VR\launch.ps1, which the test scripts use.
param([switch]$Play, [string]$PlayDir = $env:NFS5VR_PLAY, [switch]$NoBuild)
$ErrorActionPreference = 'Stop'
$Src = Split-Path $PSScriptRoot -Parent; $Work = Split-Path $Src -Parent
$Py = Join-Path $Work 'toolchain\python\python.exe'; if (-not (Test-Path $Py)) { $Py = 'python' }
$TestGame = if ($env:NFS5VR_GAME) { $env:NFS5VR_GAME } else { Join-Path $Work 'testgame' }
if ($Play -and -not $PlayDir) { throw 'name the play copy: -PlayDir <folder>, or set NFS5VR_PLAY' }
$Game = if ($Play) { $PlayDir } else { $TestGame }
if (-not (Test-Path (Join-Path $Game 'nfs5.exe'))) { throw "no game copy at $Game" }
if (Get-Process -Name nfs5 -ErrorAction SilentlyContinue) { throw 'nfs5 is running; close it first' }
# a running launcher locks its exe: refuse before anything is copied, not halfway
if (Get-Process -Name 'NFS5 VR Launcher' -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($Game, 'OrdinalIgnoreCase') }) { throw "NFS5 VR Launcher.exe is open in $Game; close it first" }

if (-not $NoBuild) {
  foreach ($script in 'backend\build.py', 'integration\build.py', 'launcher\build.py') {   # the observer embeds the driver's SHA: backend first
    & $Py -B (Join-Path $Src $script) | Select-String 'error|warning|DLL|built' | Select-Object -First 12
    if ($LASTEXITCODE) { throw "$script failed: nothing installed" }
  }
}
$dll = Join-Path $Src 'backend\dx11z_live_native.dll'
Copy-Item $dll (Join-Path $Game 'Drivers\dx7\dx7z.dll') -Force
Copy-Item $dll (Join-Path $Game 'Drivers\dx7z.dll') -Force
Copy-Item (Join-Path $Src 'integration\LiveNative.asi') (Join-Path $Game 'LiveNative.asi') -Force
$hud = Join-Path $Src 'desktop_hud\DesktopHUD_rc3.asi'
if (Test-Path $hud) { Copy-Item $hud (Join-Path $Game 'DesktopHUD.asi') -Force }
# DesktopHUD only attaches next to the renderer it was validated with.
Set-Content (Join-Path $Game 'DesktopHUD.renderer.sha256') ((Get-FileHash $dll -Algorithm SHA256).Hash.ToLower()) -NoNewline
Copy-Item (Join-Path $Src 'launcher\NFS5 VR Launcher.exe') $Game -Force
New-Item -ItemType Directory -Force (Join-Path $Game 'VR') | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'game_copy\README-zh.txt') (Join-Path $Game 'VR') -Force
foreach ($file in 'NFS5VRPreview.ini', 'nfs5_enhanced.ini', 'DesktopHUD.release', 'preview.enabled') {
  if (-not (Test-Path (Join-Path $Game $file)) -and -not (Test-Path (Join-Path $Game "$file.off"))) { Copy-Item (Join-Path $PSScriptRoot "game_copy\$file") $Game }
}
. (Join-Path $PSScriptRoot 'ini.ps1')
Set-IniValue (Join-Path $Game 'nfs5.ini') 'NFS5' 'ThrashDriver' 'dx7'   # the game's render driver: Drivers\dx7, where ours goes
if (-not (Test-Path (Join-Path $Game 'DesktopHUD.ini'))) { Copy-Item (Join-Path $Src 'desktop_hud\DesktopHUD.ini') $Game }
if (-not (Test-Path (Join-Path $Game 'Drivers\dx7\openxr_loader.dll'))) { Write-Warning 'VR needs the 32-bit openxr_loader.dll (Khronos OpenXR-SDK release) in Drivers\dx7 of the game' }
if ($Play) {   # the launcher replaces the .cmd launchers and their PowerShell helpers
  foreach ($old in 'Play NFS5 VR (PSVR2).cmd', 'Play NFS5 Flat.cmd', 'VR\launch.ps1', 'VR\ini.ps1') { Remove-Item (Join-Path $Game $old) -ErrorAction SilentlyContinue }
} else {
  Copy-Item (Join-Path $PSScriptRoot 'launch.ps1'), (Join-Path $PSScriptRoot 'ini.ps1') (Join-Path $Game 'VR') -Force
  Copy-Item (Join-Path $PSScriptRoot 'game_copy\*.cmd') $Game -Force
}
"installed into $Game (dx7z $((Get-FileHash $dll).Hash.Substring(0, 8).ToLower()))"
