# Plain script, no Pester. Run: powershell -File tests\config.Tests.ps1
if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
. "$PSScriptRoot/../banding.ps1"
$fail = 0
function Check($name, $ok) { if ($ok) { "ok   $name" } else { "FAIL $name"; $script:fail++ } }
$cfg = Join-Path ([IO.Path]::GetTempPath()) "demura-test.txt"
Set-Content $cfg "enabled=1","sdr_white_nits=120","curve=0.3:0.1,1:0.15","debug_swap_red_blue=0"
$c = Read-Cfg $cfg
Check "reads enabled and white" ($c.enabled -and $c.sdr_white_nits -eq 120)
Check "reads curve" ($c.curve.Count -eq 2 -and $c.curve[1][1] -eq 0.15)
Set-Key "enabled" 0
Check "Set-Key changes one key" (-not (Read-Cfg $cfg).enabled -and (Read-Cfg $cfg).sdr_white_nits -eq 120)
Remove-Item $cfg
exit $fail
