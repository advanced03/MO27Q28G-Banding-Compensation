# Failure paths
if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
. "$PSScriptRoot/../banding.ps1"
$tmp = Join-Path ([IO.Path]::GetTempPath()) "demura-err"
Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory $tmp | Out-Null
$dest = $tmp; $here = $tmp
$fail = 0
function Check($name, $ok) { if ($ok) { "ok   $name" } else { "FAIL $name"; $script:fail++ } }
$crash = Join-Path $tmp "crashes.txt"; Set-Content $crash "garbage"
Check "damaged crash line is ignored" ((Register-Crash $crash) -eq "retry" -and @(Get-Content $crash).Count -eq 1)
Write-Log "same" -once; Write-Log "same" -once
Check "repeated message is logged once" (@(Get-Content (Join-Path $tmp "watcher.log")).Count -eq 1)
function Wait-Spin {}
function Remove-Dll {}
function Get-Loaded { $script:loaded }
function Test-Watcher { $script:watching }
function Stops { try { Stop-Demura; $true } catch { $false } }
$watching = $false; $loaded = $false
Check "stop succeeds" (Stops)
$watching = $true
Check "stop fails when the watcher keeps running" (-not (Stops))
$watching = $false; $loaded = $true
Check "stop fails when the DLL stays loaded" (-not (Stops))
$m = Join-Path $tmp "mask.f32"
[IO.File]::WriteAllBytes($m, (New-Object byte[] 64))
Check "zero mask is reported as empty" (Test-MaskEmpty)
[IO.File]::WriteAllBytes($m, [byte[]](0,0,0,60))
Check "real mask is not reported as empty" (-not (Test-MaskEmpty))
Remove-Item $tmp -Recurse -Force
exit $fail
