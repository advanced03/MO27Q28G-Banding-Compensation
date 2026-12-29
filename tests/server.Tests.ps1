# Starts the local tuning server with a temporary config and checks its access rules.
if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
$tmp = Join-Path ([IO.Path]::GetTempPath()) "demura-srv.txt"
Copy-Item "$PSScriptRoot/../demura/config.txt" $tmp -Force
$job = Start-Job -ArgumentList "$PSScriptRoot/../banding.ps1", $tmp {
  param($script, $file)
  if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
  . $script
  function explorer.exe {}
  $cfg = $file
  Tune
}
$url = "http://localhost:8766"; $fail = 0
function Status($method, $path, $origin, $body) {
  $p = @{ Uri = "$url$path"; Method = $method; UseBasicParsing = $true }
  if ($origin) { $p.Headers = @{ Origin = $origin } }
  if ($body) { $p.Body = $body }
  try { (Invoke-WebRequest @p).StatusCode } catch { [int]$_.Exception.Response.StatusCode }
}
function Check($name, $ok) { if ($ok) { "ok   $name" } else { "FAIL $name"; $script:fail++ } }
for ($i = 0; $i -lt 50 -and (Status GET "/api/config") -ne 200; $i++) { Start-Sleep -Milliseconds 200 }
Check "serves config" ((Status GET "/api/config") -eq 200)
Check "serves tune page" ((Status GET "/") -eq 200)
Check "unknown path is 404" ((Status GET "/../banding.ps1") -eq 404)
Check "foreign origin cannot write" ((Status POST "/api/config" "http://evil.example" '{"enabled":false}') -eq 400)
Check "own origin can write" ((Status POST "/api/config" $url '{"enabled":false}') -eq 200 -and (Get-Content $tmp) -contains "enabled=0")
Check "reports whether a previous mask exists" ((Status GET "/api/mask/restore") -eq 200)
Check "wrong mask size is refused" ((Status POST "/api/mask" $url "abc") -eq 400)
Check "finish stops the server" ((Status POST "/api/finish" $url) -eq 200 -and (Wait-Job $job -Timeout 10))
Remove-Job $job -Force

# de terminal ziet dat de pagina open is en kan de sessie beeindigen
$dir = Join-Path ([IO.Path]::GetTempPath()) "demura-page"
New-Item -ItemType Directory -Force $dir | Out-Null
. "$PSScriptRoot/../banding.ps1"
$job = Start-Job -ArgumentList "$PSScriptRoot/../banding.ps1", $tmp, $dir {
  param($script, $file, $folder)
  if (-not $env:SystemRoot) { $env:SystemRoot = "/tmp"; $env:ProgramFiles = "/tmp" }
  . $script
  function explorer.exe {}
  $cfg = $file; $dest = $folder
  Tune
}
for ($i = 0; $i -lt 50 -and -not (Test-Page); $i++) { Start-Sleep -Milliseconds 200 }
Check "open page is detected" (Test-Page)
$null = Status POST "/api/config" $url '{"enabled":false}'
Set-Content (Join-Path $dir "page.stop") 1
Check "terminal can end the session" ([bool](Wait-Job $job -Timeout 10) -and -not (Test-Page))
Check "ended session switches the correction back on" ((Get-Content $tmp) -contains "enabled=1")
Remove-Job $job -Force; Remove-Item $tmp; Remove-Item $dir -Recurse -Force
exit $fail
