@echo off
rem Rebuild demura\mask.f32 from an analysis folder and swap it into DWM.
rem Usage: apply_mask.cmd [analysis_dir]  (default: analysis). Asks for admin itself.
rem (Start-Process rejects an empty -ArgumentList, so only pass it when there is an argument)
net session >nul 2>&1 && goto :elevated
if "%~1"=="" (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
) else (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -ArgumentList '%~1' -Verb RunAs"
)
exit /b
:elevated
cd /d "%~dp0"
set DIR=%~1
if "%DIR%"=="" set DIR=analysis
(
  python make_dwm_mask.py --ratio "%DIR%\ratio.npy" && python demura_ctl.py stop && python demura_ctl.py install
  python demura_ctl.py status
) > apply_mask.log 2>&1
start "" pythonw demura_ctl.py watch
