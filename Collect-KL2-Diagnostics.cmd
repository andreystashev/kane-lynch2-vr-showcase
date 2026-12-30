@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Collect-KL2-Diagnostics.ps1" -PackageDirectory "%~dp0."
if errorlevel 1 pause
