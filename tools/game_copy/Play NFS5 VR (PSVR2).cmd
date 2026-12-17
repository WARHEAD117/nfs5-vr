@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0VR\launch.ps1" vr
if errorlevel 1 pause
