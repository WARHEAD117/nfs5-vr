@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0VR\launch.ps1" check
if errorlevel 1 pause
