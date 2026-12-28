# Switching resolutions keeps every mask
if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
. "$PSScriptRoot/../banding.ps1"
$dest = Join-Path ([IO.Path]::GetTempPath()) "demura-res"; $here = $dest
Remove-Item $dest -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory "$dest/demura" | Out-Null
$cfg = "$dest/config.txt"; Copy-Item "$PSScriptRoot/../demura/config.txt" $cfg
$fail = 0
function Check($name, $ok) { if ($ok) { "ok   $name" } else { "FAIL $name"; $script:fail++ } }
function Size { (Get-Item "$dest/mask.f32").Length }
Sync-Resolution 64 36
Check "new mask has the screen size" ((Size) -eq 64 * 36 * 4 -and (Read-Cfg $cfg).mask_width -eq 64)
[IO.File]::WriteAllBytes("$dest/mask.f32", [byte[]](,7 * (64 * 36 * 4)))
Sync-Resolution 128 54
Check "other resolution gets its own mask" ((Size) -eq 128 * 54 * 4 -and (Read-Cfg $cfg).mask_height -eq 54)
Sync-Resolution 64 36
Check "old mask comes back" ([IO.File]::ReadAllBytes("$dest/mask.f32")[0] -eq 7)
Remove-Item $dest -Recurse -Force
exit $fail
