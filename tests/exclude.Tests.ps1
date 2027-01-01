# Excluded games
if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
. "$PSScriptRoot/../banding.ps1"
$tmp = Join-Path ([IO.Path]::GetTempPath()) "demura-excl"
New-Item -ItemType Directory -Force $tmp | Out-Null
$dest = $tmp; $fail = 0
function Check($name, $ok) { if ($ok) { "ok   $name" } else { "FAIL $name"; $script:fail++ } }
Check "path becomes a process name" ((ConvertTo-ProcessName '"C:\Games\My Game.exe"') -eq "My Game")
$refused = $false; try { ConvertTo-ProcessName "dwm.exe" } catch { $refused = $true }
Check "system process is refused" $refused
Set-Excluded @()
Check "empty list" (@(Get-Excluded).Count -eq 0)
$me = (Get-Process -Id $PID).ProcessName
$antiCheat = @("no-such-process")
Check "nothing blocks" (-not (Get-Blocker))
Set-Excluded @($me, $me)
Check "running excluded program blocks" ((Get-Blocker) -eq $me -and @(Get-Excluded).Count -eq 1)
Remove-Item $tmp -Recurse -Force
exit $fail
