# NFS5 VR launcher for the game copy this script sits in (<game>\VR\launch.ps1).
#   launch.ps1 vr       PSVR2/SteamVR: TL reprojection, camera follows the headset (Mode=1)
#   launch.ps1 desktop  off-screen eye test without a headset (Mode=2)
#   launch.ps1 check    desktop check without a headset: high-resolution eyes on the desktop window, mouse look
#                       (hold the right button: turn the head, + Shift: move it, middle button: reset; F10 cycles views)
#   launch.ps1 flat     the flat DX11 game (Mode=3): the game's own camera and look, plus live car reflections
# In VR: F6 recenter (sit straight first), F7 pause/resume preview, F8 stop preview until restart.
param([ValidateSet('vr', 'desktop', 'check', 'flat')][string]$Mode = 'vr')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'ini.ps1')
$Game = Split-Path $PSScriptRoot -Parent
$preview = Join-Path $Game 'NFS5VRPreview.ini'; $enhanced = Join-Path $Game 'nfs5_enhanced.ini'
$enabled = Join-Path $Game 'preview.enabled'; $disabled = Join-Path $Game 'preview.enabled.off'

function Fail([string]$message) { Write-Host "ERROR: $message" -ForegroundColor Red; exit 1 }
if (Get-Process -Name nfs5 -ErrorAction SilentlyContinue) { Fail 'NFS5 is already running; close it first.' }

# ResolutionScale: the flat game draws at the display's size (0: fitted to the screen, sharp); with a headset or the
# desktop checks the window is only a spectator view, kept at the game's own 640x480 (1) to leave the GPU to the eyes.
Set-IniValue $enhanced 'Dx11' 'ResolutionScale' $(if ($Mode -eq 'flat') { '0' } else { '1' })
if (-not (Test-Path $enabled)) {
  if (Test-Path $disabled) { Rename-Item $disabled 'preview.enabled' } else { Set-Content $enabled 'Claude NFS5 VR preview' -Encoding ascii }
}
Set-IniValue $preview 'Preview' 'Mode' $(if ($Mode -eq 'vr') { '1' } elseif ($Mode -eq 'flat') { '3' } else { '2' })
if ($Mode -eq 'flat') {
  Set-IniValue $preview 'Preview' 'AutoArm' '1'; Set-IniValue $preview 'Preview' 'MouseLook' '0'
  Set-IniValue $enhanced 'Dx11' 'VrDesktopView' '0'; Set-IniValue $enhanced 'Dx11' 'VrTlEyes' '1'   # the observer's mirror-pass camera (reflections)
} else {
  Set-IniValue $preview 'Preview' 'AutoArm' '1'
  Set-IniValue $preview 'Preview' 'CaptureOwners' '0'
  Set-IniValue $preview 'Preview' 'SnapshotOwner' '0'
  Set-IniValue $enhanced 'Dx11' 'VrTlEyes' '1'
  if ($Mode -eq 'check') {
    Set-IniValue $preview 'Preview' 'EyeWidth' '1700'; Set-IniValue $preview 'Preview' 'EyeHeight' '1734'   # half the PSVR2 eye, same shape
    Set-IniValue $preview 'Preview' 'MouseLook' '1'; Set-IniValue $enhanced 'Dx11' 'VrDesktopView' '1'
  } else {
    Set-IniValue $preview 'Preview' 'EyeWidth' '768'; Set-IniValue $preview 'Preview' 'EyeHeight' '576'
    Set-IniValue $preview 'Preview' 'MouseLook' '0'; Set-IniValue $enhanced 'Dx11' 'VrDesktopView' '0'
  }
}

if ($Mode -eq 'vr') {
  # The game is 32-bit: point only this process at SteamVR's 32-bit OpenXR runtime, so another
  # registered runtime (Oculus, Virtual Desktop) can never be picked up by accident.
  $key = 'HKLM:\SOFTWARE\WOW6432Node\Khronos\OpenXR\1\AvailableRuntimes'
  $runtime = (Get-Item $key -ErrorAction SilentlyContinue).Property | Where-Object { $_ -like '*steamxr_win32.json' -and (Test-Path $_) } | Select-Object -First 1
  if (-not $runtime) { Fail 'SteamVR 32-bit OpenXR runtime (steamxr_win32.json) is not registered.' }
  $env:XR_RUNTIME_JSON = $runtime
  if (-not (Get-Process -Name vrserver -ErrorAction SilentlyContinue)) {
    Write-Host 'Starting SteamVR...'; Start-Process 'steam://rungameid/250820'
    $deadline = (Get-Date).AddSeconds(90)
    while (-not (Get-Process -Name vrserver -ErrorAction SilentlyContinue)) { if ((Get-Date) -gt $deadline) { Fail 'SteamVR did not start within 90 s.' }; Start-Sleep -Seconds 2 }
    Start-Sleep -Seconds 5
  }
  Write-Host "OpenXR runtime: $runtime"
  Write-Host 'Put the headset on, sit straight, start a race, then press F6 to recenter.'
}

Start-Process -FilePath (Join-Path $Game 'nfs5.exe') -WorkingDirectory $Game | Out-Null
Write-Host "NFS5 started ($Mode)."
