@echo off
rem Start the banding correction: the watcher injects the DLL into DWM, keeps the composition pin
rem up, auto-unloads for anti-cheat and listens for Ctrl+Alt+Shift+F12 / F11. Asks for admin itself.
net session >nul 2>&1 || (powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs" & exit /b)
cd /d "%~dp0"
start "" pythonw demura_ctl.py watch
