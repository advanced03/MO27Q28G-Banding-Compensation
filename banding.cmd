@echo off
net session >nul 2>&1 || (powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs" & exit /b)
cd /d "%~dp0"
rem klassiek consolevenster: alleen daar kan het script de lettergrootte instellen
start "" conhost.exe powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0banding.ps1"
