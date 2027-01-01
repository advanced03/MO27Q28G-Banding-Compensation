# Menu follows the current state
if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
. "$PSScriptRoot/../banding.ps1"
$fail = 0
function Check($name, $s, $shown, $hidden) {
  $a = @(Get-Items $s | ForEach-Object { $_[3] })
  if (-not ($shown | Where-Object { $_ -notin $a }) -and -not ($hidden | Where-Object { $_ -in $a })) { "ok   $name" }
  else { "FAIL $name ($($a -join ','))"; $script:fail++ }
}
Check "stopped" @{} "start","autoon" "stop","autooff","unlock"
Check "running" @{ watcher = $true; auto = $true } "stop","autooff" "start","autoon"
Check "loaded without watcher" @{ loaded = $true } "stop" "start"
Check "locked out" @{ locked = $true } "unlock" "stop"
exit $fail
