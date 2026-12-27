if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
. "$PSScriptRoot/../banding.ps1"
$f = Join-Path ([IO.Path]::GetTempPath()) "crashes-test.txt"; Remove-Item $f -ErrorAction SilentlyContinue
$t = [datetime]"2026-01-01T12:00:00"; $fail = 0
$r = (Register-Crash $f $t), (Register-Crash $f $t.AddMinutes(1)), (Register-Crash $f $t.AddMinutes(2))
if (($r -join ",") -eq "retry,retry,lock") { "ok   third restart locks" } else { "FAIL $r"; $fail++ }
if ((Register-Crash $f $t.AddMinutes(30)) -eq "retry") { "ok   old restarts expire" } else { "FAIL expiry"; $fail++ }
Remove-Item $f; exit $fail
