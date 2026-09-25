@echo off
rem Swap in the current build and mark this dwmcore.dll as tested. Run as Administrator.
rem Afterwards start the correction with demura_start.cmd.
cd /d "%~dp0"
(
  python demura_ctl.py stop
  python demura_ctl.py install
  python demura_ctl.py trust
  python demura_ctl.py status
) > finish_setup.log 2>&1
