@echo off
rem Stop the banding correction: tell the watcher to unload the DLL and exit. Asks for admin itself.
net session >nul 2>&1 || (powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs" & exit /b)
cd /d "%~dp0"
python demura_ctl.py stop
