@echo off
rem First-run: install files, inject with the red/blue debug swap, print status. Run as Administrator.
cd /d "%~dp0"
(
  python demura_ctl.py install && python demura_ctl.py inject --untested
  python demura_ctl.py status
) > first_run.log 2>&1
