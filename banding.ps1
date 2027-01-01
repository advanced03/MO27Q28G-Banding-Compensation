# PowerShell port of demura_ctl.py and tune_server.py (GPL-3.0). No Python needed.
param([string]$cmd = "menu", [string]$id = "")
$ErrorActionPreference = "Stop"
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
$here = $PSScriptRoot
$dest = "$env:SystemRoot\Temp\demura"
$dll  = "$dest\dwm_demura.dll"
$cfg  = "$dest\config.txt"
$task = "WOLED Demura"
$app  = "$env:ProgramFiles\WoledDemura"   # alleen beheerders kunnen hier schrijven
$antiCheat = "vgc","easyanticheat","easyanticheat_eos","beservice","beservice_x64","eaanticheat.gameservice","faceitservice","faceit","gamemon","gamemon64","sguard64","pnkbstra"

Add-Type @"
using System; using System.Runtime.InteropServices;
public static class W {
 [DllImport("kernel32")] public static extern IntPtr OpenProcess(uint a, bool i, int p);
 [DllImport("kernel32")] public static extern IntPtr VirtualAllocEx(IntPtr h, IntPtr a, IntPtr s, uint t, uint p);
 [DllImport("kernel32")] public static extern bool VirtualFreeEx(IntPtr h, IntPtr a, IntPtr s, uint t);
 [DllImport("kernel32")] public static extern bool WriteProcessMemory(IntPtr h, IntPtr a, byte[] b, IntPtr s, IntPtr w);
 [DllImport("kernel32")] public static extern IntPtr CreateRemoteThread(IntPtr h, IntPtr a, IntPtr s, IntPtr f, IntPtr arg, uint fl, IntPtr id);
 [DllImport("kernel32")] public static extern uint WaitForSingleObject(IntPtr h, uint ms);
 [DllImport("kernel32")] public static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32", CharSet=CharSet.Unicode)] public static extern IntPtr GetModuleHandleW(string n);
 [DllImport("kernel32", CharSet=CharSet.Ansi)] public static extern IntPtr GetProcAddress(IntPtr m, string n);
 [DllImport("kernel32")] public static extern IntPtr GetStdHandle(int n);
 [DllImport("kernel32")] public static extern bool GetConsoleMode(IntPtr h, out uint m);
 [DllImport("kernel32")] public static extern bool SetConsoleMode(IntPtr h, uint m);
 [DllImport("user32")] public static extern IntPtr GetDC(IntPtr w);
 [DllImport("user32")] public static extern int ReleaseDC(IntPtr w, IntPtr dc);
 [DllImport("gdi32")] public static extern int GetDeviceCaps(IntPtr dc, int i);
 [DllImport("user32")] public static extern short GetAsyncKeyState(int k);
 [DllImport("user32")] public static extern int GetWindowLong(IntPtr h, int i);
 [DllImport("user32")] public static extern int SetWindowLong(IntPtr h, int i, int v);
 [DllImport("user32")] public static extern bool ShowWindow(IntPtr h, int c);
 [DllImport("user32")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
}
"@

function Get-Dwm {
  $s = (Get-Process -Id $PID).SessionId
  Get-Process dwm | Where-Object SessionId -eq $s | Select-Object -First 1
}
function Get-Loaded { (Get-Dwm).Modules | Where-Object ModuleName -eq "dwm_demura.dll" }
# de opstarttijd verandert niet tijdens dit proces, dus maar een keer aan WMI vragen
function Get-Boot {
  if (-not $script:boot) { $script:boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToString("s") }
  $script:boot
}

function Invoke-Remote([IntPtr]$h, [string]$fn, [IntPtr]$arg) {
  $f = [W]::GetProcAddress([W]::GetModuleHandleW("kernel32.dll"), $fn)
  $t = [W]::CreateRemoteThread($h, 0, 0, $f, $arg, 0, 0)
  if ($t -eq [IntPtr]::Zero) { throw "CreateRemoteThread failed" }
  $r = [W]::WaitForSingleObject($t, 10000); [void][W]::CloseHandle($t)
  # loopt de thread nog, dan mag de aanroeper het geheugen niet vrijgeven
  if ($r -ne 0) { throw "DWM did not answer in time" }
}

# Uitgezonderde games: een procesnaam per regel (zonder .exe), naast de vaste anti-cheatlijst
function Get-Excluded { @(Get-Content "$dest\exclude.txt" -ErrorAction SilentlyContinue | Where-Object { $_ }) }
function Get-Blocker {
  $names = @($antiCheat) + @(Get-Excluded | ForEach-Object { [Management.Automation.WildcardPattern]::Escape($_) })
  Get-Process -Name $names -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty ProcessName
}
function ConvertTo-ProcessName($text) {
  $n = "$text".Trim().Trim('"').Split([char[]]'\/')[-1] -replace '\.exe$', ''
  # deze draaien altijd: uitzonderen zou de correctie blijvend uitzetten
  if (-not $n -or $n -in "dwm","explorer","powershell","pwsh","csrss","winlogon","svchost") { throw "'$n' cannot be excluded." }
  $n
}
function Set-Excluded($names) { Set-Content "$dest\exclude.txt" @($names | Sort-Object -Unique) -Encoding UTF8 }

function Edit-Excluded {
  if (-not (Test-Path $cfg)) { throw "Not installed yet: run the test first" }
  while ($true) {
    Clear-Host; Write-Host ""
    Say "The correction is unloaded while one of these runs:" Cyan
    $list = @(Get-Excluded)
    if (-not $list) { Say "(no games added)" }
    for ($i = 0; $i -lt $list.Count; $i++) { Say "-$($i + 1)  $($list[$i])" }
    Write-Host ""
    Say "Running programs with a window:" Cyan
    $open = @(Get-Process | Where-Object { $_.MainWindowHandle -ne 0 -and $_.ProcessName -notin $list -and $_.ProcessName -notin "explorer","powershell","pwsh" } |
      Select-Object -ExpandProperty ProcessName | Sort-Object -Unique)
    for ($i = 0; $i -lt $open.Count; $i++) { Say " $($i + 1)  $($open[$i])" }
    Write-Host ""
    Say "Number = add, -number = remove, or type the name or path of an .exe."
    try { [Console]::CursorVisible = $true } catch {}   # het menu verbergt de cursor
    $in = "$(Read-Host '   Choice (Enter = back)')".Trim()
    if (-not $in) { return }
    try {
      $n = 0
      if ([int]::TryParse($in, [ref]$n)) {
        if ($n -gt 0 -and $n -le $open.Count) { Set-Excluded ($list + (ConvertTo-ProcessName $open[$n - 1])) }
        elseif ($n -lt 0 -and -$n -le $list.Count) { Set-Excluded ($list | Where-Object { $_ -ne $list[-$n - 1] }) }
        else { throw "No entry with that number." }
      } else { Set-Excluded ($list + (ConvertTo-ProcessName $in)) }
    } catch { Say "$_" Red; Start-Sleep -Seconds 3 }
  }
}

# Fouten van verborgen processen en het menu bewaren; -once voorkomt herhaalde regels
function Write-Log($msg, [switch]$once) {
  if ($once -and $msg -eq $script:lastLog) { return }
  $script:lastLog = $msg
  $file = if (Test-Path $dest) { Join-Path $dest "watcher.log" } else { Join-Path $here "error.log" }
  try {
    if ((Test-Path $file) -and (Get-Item $file).Length -gt 1MB) { Remove-Item $file }
    Add-Content $file "$((Get-Date).ToString('s')) $msg"
  } catch {}
}
function Deny($msg) { Write-Host $msg; Write-Log $msg -once }

function Add-Dll([switch]$untested) {
  if (Test-Path "$dest\lockout.txt") { Deny "Blocked after a DWM crash (use Clear crash lockout)."; return }
  if (Get-Loaded) { return }   # de watcher komt hier elke 2 s: dan niets hashen
  if (-not $untested -and $script:refused -ge 3) { return }
  $blocker = Get-Blocker
  if ($blocker) { Deny "Not loaded: $blocker is running."; return }
  $hash = (Get-FileHash "$env:SystemRoot\System32\dwmcore.dll").Hash
  if (-not $untested -and @(Get-Content "$dest\trusted.txt" -ErrorAction SilentlyContinue) -notcontains $hash) {
    Deny "This dwmcore.dll has not been tested yet. Run the test first."; return }
  if (-not $untested -and -not (Test-DllApproved)) { Deny "The installed DLL is not the one that passed the colour test."; return }
  $p = Get-Dwm
  $h = [W]::OpenProcess(0x43A, $false, $p.Id)
  if ($h -eq [IntPtr]::Zero) { throw "OpenProcess(dwm) failed" }
  try {
    $bytes = [Text.Encoding]::Unicode.GetBytes("$dll`0")
    $mem = [W]::VirtualAllocEx($h, 0, $bytes.Length, 0x3000, 4)
    if ($mem -eq [IntPtr]::Zero) { throw "Could not allocate memory in DWM" }
    if (-not [W]::WriteProcessMemory($h, $mem, $bytes, $bytes.Length, 0)) { throw "Could not write into DWM" }
    "$($p.Id)|$(Get-Boot)" | Set-Content "$dest\injected.txt"
    Invoke-Remote $h "LoadLibraryW" $mem
    [void][W]::VirtualFreeEx($h, $mem, 0, 0x8000)
  } finally { [void][W]::CloseHandle($h) }
  if (Get-Loaded) { $script:refused = 0; Write-Host "Loaded into DWM" }
  else {
    $script:refused++
    Remove-Item "$dest\injected.txt"
    Deny "The DLL refused to load, see $dest\dwm_demura.log"
    if ($script:refused -eq 3) { Write-Log "Giving up after 3 attempts. Choose Start to try again." }
  }
}

function Remove-Dll {
  $m = Get-Loaded
  if ($m) {
    $h = [W]::OpenProcess(0x43A, $false, (Get-Dwm).Id)
    if ($h -eq [IntPtr]::Zero) { throw "OpenProcess(dwm) failed" }
    try { Invoke-Remote $h "FreeLibrary" $m.BaseAddress } finally { [void][W]::CloseHandle($h) }
  }
  if (-not (Get-Loaded)) { Remove-Item "$dest\injected.txt" -ErrorAction SilentlyContinue }
}

function Test-DllApproved {
  $ok = Get-Content "$app\dll.sha256" -ErrorAction SilentlyContinue
  [bool]$ok -and (Test-Path $dll) -and (Get-FileHash $dll).Hash -eq $ok
}

# C:\Windows\Temp is voor iedereen beschrijfbaar: een vooraf aangemaakte map eerst volledig overnemen
function Get-SignedInUser {
  $u = (Get-CimInstance Win32_ComputerSystem).UserName
  if ($u) { $u } else { "$env:USERDOMAIN\$env:USERNAME" }
}

# Vangnet voor de kleurentest: draait verborgen en herstelt als het testvenster is gesloten
function Undo-Test($id) {
  Start-Sleep -Seconds 60
  if ((Get-Content "$dest\test.id" -ErrorAction SilentlyContinue) -eq $id) { Set-Key "debug_swap_red_blue" 0; Remove-Dll }
}

function Protect-Dest {
  if ((Test-Path $dest) -and ((Get-Item $dest -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "$dest is a link. Delete it and try again." }
  New-Item -ItemType Directory -Force $dest | Out-Null
  icacls $dest /setowner "*S-1-5-32-544" /T /C /L | Out-Null
  icacls $dest /reset /T /C /L | Out-Null
  $user = Get-SignedInUser
  icacls $dest /inheritance:r /grant:r "*S-1-5-32-544:(OI)(CI)F" "*S-1-5-18:(OI)(CI)F" "*S-1-5-90-0:(OI)(CI)RX" "${user}:(OI)(CI)RX" | Out-Null
  if ($LASTEXITCODE -ne 0) { throw "Could not secure $dest" }
  if (Get-ChildItem $dest -Force | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }) { throw "$dest contains links. Delete it and try again." }
  $user
}

# Echte pixels van het hoofdscherm, ongeacht de Windows-schaling
function Get-Resolution {
  $dc = [W]::GetDC([IntPtr]::Zero)
  $r = [W]::GetDeviceCaps($dc, 118), [W]::GetDeviceCaps($dc, 117)
  [void][W]::ReleaseDC([IntPtr]::Zero, $dc)
  $r
}

# Zet config en masker op de resolutie van het scherm; maskers van andere resoluties blijven bewaard
function Sync-Resolution([int]$w, [int]$h) {
  $old = Read-Cfg $cfg
  $mask = (Join-Path $dest "mask.f32"); $size = [long]$w * $h * 4
  $exists = Test-Path $mask
  if ($exists -and $old.mask_width -eq $w -and $old.mask_height -eq $h -and (Get-Item $mask).Length -eq $size) { return }
  if ($exists) {
    Copy-Item $mask (Join-Path $dest "mask_$($old.mask_width)x$($old.mask_height).f32") -Force
    Remove-Item (Join-Path $dest "mask.prev") -Force -ErrorAction SilentlyContinue
  }
  $source = (Join-Path $dest "mask_${w}x${h}.f32"), (Join-Path $here "demura/mask.user.f32") |
    Where-Object { (Test-Path $_) -and (Get-Item $_).Length -eq $size } | Select-Object -First 1
  if ($source) { Copy-Item $source $mask -Force }
  else { [IO.File]::WriteAllBytes($mask, (New-Object byte[] $size)) }   # neutraal masker
  Set-Key "mask_width" $w
  Set-Key "mask_height" $h
}

function Install-Files {
  if (-not (Test-Path "$here\build\dwm_demura.dll")) { throw "Build the DLL first" }
  if ((Test-Path $dest) -and (Get-Loaded)) { throw "The DLL is still loaded, choose Stop first" }
  $user = Protect-Dest
  # dezelfde DLL als de goedgekeurde: een afgebroken test maakt de eerdere uitslag niet ongeldig
  if ((Get-FileHash "$here\build\dwm_demura.dll").Hash -ne (Get-Content "$app\dll.sha256" -ErrorAction SilentlyContinue)) {
    Remove-Item "$dest\trusted.txt","$dest\passed.txt" -Force -ErrorAction SilentlyContinue
  }
  Remove-Item $dll,"$dest\dwm_demura.log" -Force -ErrorAction SilentlyContinue
  Copy-Item "$here\build\dwm_demura.dll" $dest -Force
  if (-not (Test-Path $cfg)) { Copy-Item "$here\demura\config.txt" $cfg }
  $w, $h = Get-Resolution
  Sync-Resolution $w $h
  $log = "$dest\dwm_demura.log"
  if (-not (Test-Path $log)) { New-Item $log | Out-Null }
  icacls $cfg /grant "${user}:M" | Out-Null
  icacls $log /grant "*S-1-5-90-0:M" | Out-Null
}

# alleen nullen: de correctie draait dan wel, maar verandert niets
function Test-MaskEmpty {
  $f = Join-Path $dest "mask.f32"
  (Test-Path $f) -and -not [Convert]::ToBase64String([IO.File]::ReadAllBytes($f)).Trim([char[]]'A=')
}

# Alles waardoor de correctie niets doet zonder foutmelding
function Get-Warnings {
  if (-not (Test-Path $cfg)) { return }
  $c = Read-Cfg $cfg
  if (Test-MaskEmpty) { "The mask is empty: make one with New mask (M)." }
  try {
    $w, $h = Get-Resolution
    if ($w -ne $c.mask_width -or $h -ne $c.mask_height) { "Screen is ${w}x$h but the mask is $($c.mask_width)x$($c.mask_height): nothing changes." }
  } catch {}
  if (-not $c.enabled) { "The correction is switched off. Choose Start to switch it on." }
  if ($c.curve.Count -and -not ($c.curve | Where-Object { $_[1] -ne 0 })) { "All strengths are 0: nothing changes." }
  if (Test-Path $dll) { try { Assert-Tested } catch { "$_" } }   # niet getest of opnieuw gebouwd
  try {
    if (-not (Get-Loaded)) {
      $blocker = Get-Blocker
      if ($blocker -and (Test-Watcher)) { "Paused: $blocker is running." }
      elseif (Test-Watcher) { "Waiting: the DLL is not loaded (anti-cheat, hotkey or an error, see watcher.log)." }
      else { "The correction is not running: choose Start." }
    }
  } catch {}
}

function Set-Key($key, $val) {
  $t = @(Get-Content $cfg) | ForEach-Object { if ($_ -match "^$key=") { "$key=$val" } else { $_ } }
  Set-Content $cfg $t -Encoding ascii
}

# Geeft "lock" bij de derde DWM-herstart binnen 10 minuten, anders "retry"
function Register-Crash($file, [datetime]$now = (Get-Date)) {
  Add-Content $file $now.ToString("s")
  # beschadigde regels overslaan, anders loopt de crashbeveiliging vast
  $recent = @(Get-Content $file | Where-Object { $t = [datetime]::MinValue; [datetime]::TryParse($_, [ref]$t) -and $t -gt $now.AddMinutes(-10) })
  Set-Content $file $recent
  if ($recent.Count -ge 3) { "lock" } else { "retry" }
}

function Watch {
  $new = $false
  $mutex = New-Object Threading.Mutex($true, "Global\WoledDemura", [ref]$new)
  if (-not $new) { return }
  Remove-Item "$dest\stop.flag" -ErrorAction SilentlyContinue
  Add-Type -AssemblyName System.Windows.Forms
  $pin = New-Object Windows.Forms.Form
  $pin.FormBorderStyle = "None"; $pin.ShowInTaskbar = $false; $pin.BackColor = "Black"; $pin.Opacity = 0.004
  $hw = $pin.Handle
  # click-through, tool window, no activate
  [void][W]::SetWindowLong($hw, -20, ([W]::GetWindowLong($hw, -20) -bor 0x080800A0))
  $off = $false; $paused = $false; $wasDown = $false; $acSeen = [datetime]::MinValue; $tick = 0
  $retryAt = [datetime]::MinValue
  while ($true) {
    Start-Sleep -Milliseconds 100
    [Windows.Forms.Application]::DoEvents()
    $down = $true
    foreach ($k in 0x11,0x12,0x10,0x7B) { if (-not ([W]::GetAsyncKeyState($k) -band 0x8000)) { $down = $false } }
    if ($down -and -not $wasDown) { $off = -not $off; $tick = 0 }
    $wasDown = $down
    if ($tick-- -gt 0) { continue }
    $tick = 20
    try {
      if (Test-Path "$dest\stop.flag") { Remove-Dll; Remove-Item "$dest\stop.flag"; return }
      $inj = Get-Content "$dest\injected.txt" -ErrorAction SilentlyContinue
      if ($inj) {
        $id, $boot = $inj.Split("|")
        if ($boot -ne (Get-Boot)) { Remove-Item "$dest\injected.txt" }
        elseif ((Get-Dwm) -and [int]$id -ne (Get-Dwm).Id) {
          if ((Register-Crash "$dest\crashes.txt") -eq "lock") { Set-Content "$dest\lockout.txt" (Get-Date) }
          else { $retryAt = (Get-Date).AddSeconds(60) }
          Remove-Item "$dest\injected.txt" }
      }
      $blocker = Get-Blocker
      if ($blocker) {
        if (-not $paused) { Write-Log "watcher: paused, $blocker is running"; $paused = $true }
        $acSeen = Get-Date
      } elseif ($paused) { Write-Log "watcher: blocking program closed"; $paused = $false }
      if ($off -or ((Get-Date) - $acSeen).TotalSeconds -lt 15) { Remove-Dll } elseif ((Get-Date) -ge $retryAt) { Add-Dll }
      if (Get-Loaded) {
        $b = [Windows.Forms.Screen]::PrimaryScreen.Bounds
        [void][W]::SetWindowPos($hw, [IntPtr](-1), $b.Right - 1, $b.Bottom - 1, 1, 1, 0x50)
      } else { [void][W]::ShowWindow($hw, 0) }
    } catch {
      Write-Log "watcher: $_" -once
      Start-Sleep -Seconds 2
    }
  }
}

function Read-Cfg($file) {
  $o = @{ enabled = $true; sdr_white_nits = 80.0; curve = @(); mask_width = 2560; mask_height = 1440 }
  foreach ($l in Get-Content $file) {
    if ($l -match "^(mask_width|mask_height)=(\d+)") { $o[$Matches[1]] = [int]$Matches[2] }
    if ($l -match "^enabled=(.*)") { $o.enabled = $Matches[1].Trim() -ne "0" }
    if ($l -match "^sdr_white_nits=(.*)") { $o.sdr_white_nits = [double]$Matches[1] }
    if ($l -match "^curve=(.*)") { $o.curve = @($Matches[1].Split(",") | ForEach-Object { $n, $s = $_.Split(":"); ,@([double]$n, [double]$s) }) }
  }
  $o
}

function Get-Cfg {
  $o = Read-Cfg $cfg
  $o.defaults = (Read-Cfg "$here\demura\config.txt").curve
  $o.warnings = @(Get-Warnings)
  $o.empty_mask = Test-MaskEmpty
  $o | ConvertTo-Json -Depth 4 -Compress
}

function Tune($page = "") {
  if (-not (Test-Path $cfg)) { throw "Not installed yet: run the test first" }
  if ($page -eq "generate.html") { $w, $h = Get-Resolution; Sync-Resolution $w $h }
  $url = "http://localhost:8766/"
  $srv = New-Object Net.HttpListener; $srv.Prefixes.Add($url)
  try { $srv.Start() } catch { explorer.exe "$url$page"; return }  # al actief: alleen openen
  # zolang dit object bestaat weet de terminal dat de browser bezig is
  $mutex = New-Object Threading.Mutex($false, "Global\WoledDemuraPage")
  $stopFile = Join-Path $dest "page.stop"
  if (Test-Path $dest) {
    Remove-Item $stopFile -ErrorAction SilentlyContinue
    Set-Content (Join-Path $dest "page.txt") $(if ($page -eq "generate.html") { "New mask" } else { "Tune strength" })
  }
  explorer.exe "$url$page"
  $done = $false
  while ($true) {
    $next = $srv.GetContextAsync()
    $until = (Get-Date).AddMinutes(3)   # pagina weg: server stopt na 3 minuten
    while (-not $next.Wait(300)) { if ((Test-Path $stopFile) -or (Get-Date) -ge $until) { break } }
    if (-not $next.IsCompleted) { break }
    $c = $next.Result; $rq = $c.Request; $rs = $c.Response
    $done = $false; $bin = $null
    $type = "application/json"; $body = "{}"
    try {
      if ($rq.Url.AbsolutePath -eq "/api/finish" -and $rq.HttpMethod -eq "POST") {
        if ($rq.Headers["Origin"] -ne "http://localhost:8766") { throw "unexpected origin" }
        $done = $true
      } elseif ($rq.Url.AbsolutePath -eq "/api/mask" -and $rq.HttpMethod -eq "GET") {
        $bin = [IO.File]::ReadAllBytes("$dest\mask.f32"); $type = "application/octet-stream"
      } elseif ($rq.Url.AbsolutePath -eq "/api/mask/restore" -and $rq.HttpMethod -eq "GET") {
        $body = @{ exists = (Test-Path "$dest\mask.prev") } | ConvertTo-Json -Compress
      } elseif ($rq.Url.AbsolutePath -in "/api/mask", "/api/mask/restore") {
        if ($rq.HttpMethod -ne "POST" -or $rq.Headers["Origin"] -ne "http://localhost:8766") { throw "unexpected origin" }
        if ($rq.Url.AbsolutePath -eq "/api/mask") {
          $ms = New-Object IO.MemoryStream; $rq.InputStream.CopyTo($ms)
          $c2 = Read-Cfg $cfg
          if ($ms.Length -ne [long]$c2.mask_width * $c2.mask_height * 4) { throw "wrong mask size" }
          Copy-Item "$dest\mask.f32" "$dest\mask.prev" -Force
          [IO.File]::WriteAllBytes("$dest\mask.new", $ms.ToArray())
        } else {
          if (-not (Test-Path "$dest\mask.prev")) { throw "No previous mask" }
          Copy-Item "$dest\mask.prev" "$dest\mask.new" -Force
        }
        Move-Item "$dest\mask.new" "$dest\mask.f32" -Force
        # persoonlijke kopie, niet in Git; het masker is dan al geinstalleerd
        try { Copy-Item "$dest\mask.f32" "$here\demura\mask.user.f32" -Force } catch { Write-Log "personal mask copy: $_" }
      } elseif ($rq.Url.AbsolutePath -eq "/api/config") {
        if ($rq.HttpMethod -eq "POST") {
          if ($rq.Headers["Origin"] -ne "http://localhost:8766") { throw "unexpected origin" }
          $j = (New-Object IO.StreamReader($rq.InputStream)).ReadToEnd() | ConvertFrom-Json
          if ($null -ne $j.enabled) { Set-Key "enabled" ([int][bool]$j.enabled) }
          if ($null -ne $j.sdr_white_nits) { Set-Key "sdr_white_nits" ([double]$j.sdr_white_nits) }
          if ($j.curve) {
            $k = $j.curve | Sort-Object { [double]$_[0] } | ForEach-Object { "{0:G4}:{1:F3}" -f [double]$_[0], [double]$_[1] }
            Set-Key "curve" ($k -join ",")
          }
        }
        $body = Get-Cfg
      } elseif ($rq.Url.AbsolutePath -in "/", "/tune.html", "/generate.html", "/banding_test.html") {
        $type = "text/html; charset=utf-8"; $body = [IO.File]::ReadAllText("$here/" + $(if ($rq.Url.AbsolutePath -eq "/") { "tune.html" } else { $rq.Url.AbsolutePath.TrimStart("/") }))
      } else { $rs.StatusCode = 404 }
    } catch {
      $rs.StatusCode = 400; $bin = $null; $type = "text/plain; charset=utf-8"; $body = $_.Exception.Message
      Write-Log "server: $_"
    }
    if ($bin) { $b = $bin } else { $b = [Text.Encoding]::UTF8.GetBytes($body) }
    # een afgebroken verbinding mag de server niet stoppen
    try { $rs.ContentType = $type; $rs.OutputStream.Write($b, 0, $b.Length); $rs.Close() }
    catch { Write-Log "server: $_"; $rs.Abort() }
    if ($done) { break }
  }
  $srv.Stop()
  # zonder Finish afgebroken: een pagina kan de correctie uit hebben gezet
  if (-not $done) { Set-Key "enabled" 1 }
  Remove-Item $stopFile -ErrorAction SilentlyContinue
  $mutex.Dispose()
}

function Test-Watcher {
  $m = $null
  if ([Threading.Mutex]::TryOpenExisting("Global\WoledDemura", [ref]$m)) { $m.Dispose(); return $true }
  return $false
}

function Test-Page {
  $m = $null
  if ([Threading.Mutex]::TryOpenExisting("Global\WoledDemuraPage", [ref]$m)) { $m.Dispose(); return $true }
  return $false
}

# Zolang een pagina open is geen instellingen in de terminal
function Wait-Page {
  if (-not (Test-Page)) { return }
  $name = Get-Content (Join-Path $dest "page.txt") -ErrorAction SilentlyContinue
  if (-not $name) { $name = "A settings page" }
  Clear-Host; [Console]::CursorVisible = $false
  Write-Host ""
  Write-Host ("   " + (Paint " BUSY IN BROWSER " "Black" "Yellow"))
  Write-Host ""
  Say "$name is open in your browser."
  Say "Click Finish or Close there to return."
  Write-Host ""
  Say "Enter  open the page again"
  Say "Esc    end the browser session (unsaved work is lost)"
  Write-Host ""
  $i = 0
  while (Test-Page) {
    Write-Host ("`r   {0} Waiting... " -f (Paint "|/-\"[$i++ % 4] "Cyan")) -NoNewline
    $k = Read-Key 1
    if (-not $k) { continue }
    if ("$($k.Key)" -eq "Enter") { explorer.exe $(if ($name -eq "New mask") { "http://localhost:8766/generate.html" } else { "http://localhost:8766/" }) }
    elseif ("$($k.Key)" -eq "Escape") {
      Set-Content (Join-Path $dest "page.stop") 1
      Wait-Spin "Closing" { -not (Test-Page) } 10
      if (Test-Page) { throw "The browser session did not stop. Close the browser tab and wait 3 minutes." }
    }
  }
  Write-Host ""
}

function Stop-Demura {
  Set-Content "$dest\stop.flag" 1
  Wait-Spin "Stopping" { -not (Test-Watcher) } 10
  # stop.flag blijft staan, zodat een trage watcher alsnog stopt
  if (Test-Watcher) { throw "The background watcher did not stop. Try again or reboot." }
  Remove-Dll
  Remove-Item "$dest\stop.flag" -ErrorAction SilentlyContinue
  if (Get-Loaded) { throw "The DLL is still loaded in DWM. Reboot to remove it." }
}

function Uninstall {
  Say "Remove autostart, the DLL, the installed mask and your tuning? [Y/N]" Yellow
  $k = Read-Key 20 "Cancelling"
  if (-not $k -or "$($k.Key)" -ne "Y") { Say "Cancelled, nothing was removed."; return }
  if (Get-ScheduledTask $task -ErrorAction SilentlyContinue) { Unregister-ScheduledTask $task -Confirm:$false; "Removed autostart task" }
  if (Test-Path $dest) {
    Stop-Demura
    Remove-Item $dest -Recurse -Force; "Removed $dest"
  }
  $p = "$env:SystemRoot\Temp\dwm_lut_log_path.txt"
  if ((Test-Path $p) -and (Get-Content $p) -like "$dest\*") { Remove-Item $p -Force; "Removed $p" }
  if (Test-Path $app) { Remove-Item $app -Recurse -Force; "Removed $app" }
  Say "Uninstalled. Your own mask copy (demura\mask.user.f32) is still in $here" Green
}

function Open-Page($page) {
  if (-not (Test-Path $cfg)) { throw "Not installed yet: run the test first" }
  Start-Process powershell -WindowStyle Hidden -WorkingDirectory $env:SystemRoot -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" $page"
  Wait-Spin "Opening" { Test-Page } 20
  if (-not (Test-Page)) { throw "The page did not start, see $dest\watcher.log" }
}

function Test-Trusted {
  $hash = (Get-FileHash "$env:SystemRoot\System32\dwmcore.dll").Hash
  @(Get-Content "$dest\trusted.txt","$dest\passed.txt" -ErrorAction SilentlyContinue) -contains $hash
}

function Assert-Tested {
  if (-not (Test-DllApproved) -or -not (Test-Trusted)) { throw "Run the colour test first (also needed after a Windows update)" }
  $built = "$here\build\dwm_demura.dll"
  if ((Test-Path $built) -and (Get-FileHash $built).Hash -ne (Get-FileHash $dll).Hash) { throw "The DLL was rebuilt. Run the colour test again." }
}

# Vaste kopie van het script, zodat de map met de download verplaatst of weggegooid mag worden
function Install-App {
  New-Item -ItemType Directory -Force $app | Out-Null
  Copy-Item $PSCommandPath "$app\banding.ps1" -Force
}

function Register-Autostart {
  $user = Get-SignedInUser
  if ($user -ne [Security.Principal.WindowsIdentity]::GetCurrent().Name) { throw "Autostart needs the signed-in account ($user) to be an administrator" }
  $a = New-ScheduledTaskAction -Execute "powershell.exe" -Argument "-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$app\banding.ps1`" watch"
  $t = New-ScheduledTaskTrigger -AtLogOn -User $user; $t.Delay = "PT30S"
  $o = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit 0
  Register-ScheduledTask $task -Action $a -Trigger $t -Settings $o -User $user -RunLevel Highest -Force | Out-Null
}

function Start-Demura {
  Assert-Tested
  if (Test-Path "$dest\lockout.txt") { throw "Locked out after a DWM crash. Check the log, then clear the lockout." }
  Stop-Demura   # een draaiende (oudere) watcher eerst vervangen
  Set-Key "debug_swap_red_blue" 0   # na een afgebroken kleurentest
  Set-Key "enabled" 1   # Start betekent aan, ook als een pagina hem uit liet staan
  (Get-FileHash "$env:SystemRoot\System32\dwmcore.dll").Hash | Set-Content "$dest\trusted.txt"
  Install-App
  if (Get-ScheduledTask $task -ErrorAction SilentlyContinue) { Register-Autostart }
  Start-Process powershell -WindowStyle Hidden -WorkingDirectory $env:SystemRoot -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$app\banding.ps1`" watch"
  $blocker = Get-Blocker
  if ($blocker) {
    Say "Started, but paused: $blocker is running. Loads after it closes." Yellow
    return
  }
  Wait-Spin "Starting" { Get-Loaded } 10
  if (-not (Get-Loaded)) { throw "Not loaded. Close anti-cheat games and check $dest\dwm_demura.log" }
  Say "Started. On/off: Ctrl+Alt+Shift+F12" Green
  Get-Warnings | ForEach-Object { Say $_ Yellow }
}

function Invoke-Action($name) {
  if ($name -ne "exit" -and (Test-Page)) { throw "Finish in the browser first." }
  switch ($name) {
    "build"  { Build-Dll }
    "test"   { Test-Hook }
    "start"  { Start-Demura }
    "mask"   { Open-Page "mask" }
    "tune"   { Open-Page "tune" }
    "stop"   { if (Test-Path $dest) { Stop-Demura }; "Stopped" }
    "autoon" { Assert-Tested; Install-App; Register-Autostart; "Autostart enabled" }
    "autooff" { if (Get-ScheduledTask $task -ErrorAction SilentlyContinue) { Unregister-ScheduledTask $task -Confirm:$false }; "Autostart disabled" }
    "games"   { Edit-Excluded }
    "unlock"  { Remove-Item "$dest\lockout.txt","$dest\injected.txt","$dest\crashes.txt" -ErrorAction SilentlyContinue; "Lockout cleared" }
    "uninstall" { Uninstall }
  }
}

# ---- terminal UI ----------------------------------------------------------------------------
$Esc = [char]27
$Rgb = @{ White = "255;255;255"; Black = "0;0;0"; Red = "255;0;0"; Green = "0;225;0"
          Blue = "0;0;255"; Yellow = "255;215;0"; Cyan = "0;200;255" }

function Paint($text, $fg = "White", $bg = "") {
  $s = "$($Esc)[38;2;$($Rgb[$fg])m"
  if ($bg) { $s += "$($Esc)[48;2;$($Rgb[$bg])m" }
  "$s$text$($Esc)[0m"
}
function Say($text, $color = "White") { Write-Host ("   " + (Paint $text $color)) }
function Line($text = "") { Write-Host "$text$($Esc)[K" }   # regel overschrijven zonder flikkeren
function Bar([int]$count, $color = "Cyan") { Paint (([string][char]0x2588) * $count) $color }

function Initialize-Console {
  $h = [W]::GetStdHandle(-11); $mode = [uint32]0
  if ([W]::GetConsoleMode($h, [ref]$mode)) { [void][W]::SetConsoleMode($h, ($mode -bor 4)) }   # ANSI-kleuren
  # QuickEdit uit: een klik in het venster pauzeert anders het script tot je op Enter drukt
  $in = [W]::GetStdHandle(-10); $mode = [uint32]0
  if ([W]::GetConsoleMode($in, [ref]$mode)) { [void][W]::SetConsoleMode($in, (($mode -band (-bnot 0x40)) -bor 0x80)) }
  try { [Console]::BackgroundColor = "Black"; Clear-Host } catch {}
}

function Wait-Spin($label, [scriptblock]$until, [int]$seconds) {
  $end = (Get-Date).AddSeconds($seconds); $i = 0
  while ((Get-Date) -lt $end -and -not (& $until)) {
    Write-Host ("`r   {0} {1}... " -f (Paint "|/-\"[$i++ % 4] "Cyan"), $label) -NoNewline
    Start-Sleep -Milliseconds 100
  }
  Write-Host "`r$($Esc)[K" -NoNewline
}

function Show-Result($ok, $text) {
  $tag = if ($ok) { "  OK  " } else { " FAIL " }
  $bg = if ($ok) { "Green" } else { "Red" }
  $fg = if ($ok) { "Black" } else { "White" }
  foreach ($on in $true, $false, $true, $false, $true) {
    $t = if ($on) { Paint $tag $fg $bg } else { Paint $tag $bg }
    Write-Host "`r   $t " -NoNewline; Start-Sleep -Milliseconds 90
  }
  Write-Host (Paint $text "White")
}

function Read-Key([int]$seconds = 0, [string]$label = "") {
  while ([Console]::KeyAvailable) { [void][Console]::ReadKey($true) }
  $end = (Get-Date).AddSeconds($seconds)
  while ($seconds -eq 0 -or (Get-Date) -lt $end) {
    if ([Console]::KeyAvailable) { if ($label) { Write-Host "" }; return [Console]::ReadKey($true) }
    if ($label -and $seconds) {
      $left = [Math]::Max(0, ($end - (Get-Date)).TotalSeconds)
      $n = [int][Math]::Ceiling(20 * $left / $seconds)
      Write-Host ("`r   {0}{1} {2}s  {3}$($Esc)[K" -f (Bar $n), (" " * (20 - $n)), [int][Math]::Ceiling($left), $label) -NoNewline
    }
    Start-Sleep -Milliseconds 50
  }
  if ($label) { Write-Host "" }
}

# Opnieuw bouwen geeft een andere DLL en dus een nieuwe kleurentest: alleen bij gewijzigde bronnen
function Get-SourceHash {
  $files = @(Get-Item "$here\build_dll.cmd") + @(Get-ChildItem "$here\dll", "$here\third_party\minhook\src", "$here\third_party\minhook\include" -File -Recurse | Sort-Object FullName)
  ($files | ForEach-Object { (Get-FileHash $_.FullName).Hash }) -join ""
}

function Build-Dll {
  $stamp = "$here\build\source.txt"
  $source = Get-SourceHash
  if ((Test-Path "$here\build\dwm_demura.dll") -and (Get-Content $stamp -ErrorAction SilentlyContinue) -eq $source) {
    Show-Result $true "DLL is already up to date."; return
  }
  $log = "$here\build.log"
  $p = Start-Process cmd.exe -ArgumentList "/c `"`"$here\build_dll.cmd`" > `"$log`" 2>&1`"" -WorkingDirectory $here -NoNewWindow -PassThru
  [void]$p.Handle
  $start = Get-Date; $i = 0
  while (-not $p.HasExited) {
    $pos = [Math]::Abs(($i++ % 40) - 20)   # blok stuitert heen en weer
    Write-Host ("`r   {0}{1}{2} Building {3}s " -f (" " * $pos), (Bar 6), (" " * (20 - $pos)), [int]((Get-Date) - $start).TotalSeconds) -NoNewline
    Start-Sleep -Milliseconds 50
  }
  Write-Host ""
  if ($p.ExitCode -eq 0 -and (Test-Path "$here\build\dwm_demura.dll")) { Set-Content $stamp $source; Show-Result $true "DLL built." }
  else {
    Get-Content $log | Select-String "error" | Select-Object -First 8 | ForEach-Object { Say $_.Line Red }
    throw "Build failed, full output: $log"
  }
}

function Show-Swatches {
  Write-Host ""
  foreach ($row in 1..5) {
    $a = " " * 18; $b = $a
    if ($row -eq 3) { $a = "    LEFT = RED    "; $b = "   RIGHT = BLUE   " }
    Write-Host ("   " + (Paint $a "White" "Red") + "    " + (Paint $b "White" "Blue"))
  }
  Write-Host ""
}

function Test-Hook {
  if (-not (Test-Path "$here\build\dwm_demura.dll")) { throw "Build the DLL first" }
  # eerst controleren: Install-Files wist de eerdere testresultaten
  $blocker = Get-Blocker
  if ($blocker) { throw "Close $blocker first, then run the colour test." }
  if (Test-Path $dest) { Stop-Demura }
  Install-Files; Set-Key "debug_swap_red_blue" 1
  $ok = $false
  $id = "$([guid]::NewGuid())"; Set-Content "$dest\test.id" $id
  Start-Process powershell -WindowStyle Hidden -WorkingDirectory $env:SystemRoot -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" testguard $id"
  try {
    Show-Swatches
    Say "These are the original colours. They swap in a moment..."
    Start-Sleep -Seconds 4
    Add-Dll -untested
    if (-not (Get-Loaded)) { throw "The DLL is not loaded, see $dest\dwm_demura.log" }
    Start-Sleep -Milliseconds 800
    # DWM kleurt alleen wat opnieuw getekend wordt
    Clear-Host
    Start-Sleep -Milliseconds 100
    Show-Swatches
    Say "Did the blocks swap colours? [Y/N]  (not sure = N)" Yellow
    do { $k = Read-Key 30 "No answer counts as 'no'" } while ($k -and "$($k.Key)" -notin "Y","N")
    $ok = $k -and "$($k.Key)" -eq "Y"
  } finally {
    Set-Key "debug_swap_red_blue" 0
    # test.id blijft bij een fout staan, dan probeert de bewaker het nog eens
    try { Remove-Dll; if (-not (Get-Loaded)) { Remove-Item "$dest\test.id" -ErrorAction SilentlyContinue } }
    catch { Write-Log "colour test cleanup: $_" }
  }
  # alleen een echt "nee" (of geen antwoord) trekt een eerdere goedkeuring in
  if (-not $ok) { Remove-Item "$dest\trusted.txt","$dest\passed.txt","$app\dll.sha256" -Force -ErrorAction SilentlyContinue }
  if (-not $ok) { throw "Test not passed. Do not start; check $dest\dwm_demura.log" }
  New-Item -ItemType Directory -Force $app | Out-Null
  (Get-FileHash $dll).Hash | Set-Content "$app\dll.sha256"
  Set-Content "$dest\passed.txt" (Get-FileHash "$env:SystemRoot\System32\dwmcore.dll").Hash
  Show-Result $true "Test passed."
  # zonder masker valt er nog niets te starten
  if (Test-MaskEmpty) { Say "Next: make a mask with New mask (M), then Start." Yellow; return }
  Say "Start the correction now? [Y/N]" Yellow
  $k = Read-Key 10 "Skipping"
  if ($k -and "$($k.Key)" -eq "Y") { Invoke-Action "start" }
}

function Get-State {
  @{ loaded = [bool](Get-Loaded); watcher = Test-Watcher
     auto = [bool](Get-ScheduledTask $task -ErrorAction SilentlyContinue)
     locked = Test-Path "$dest\lockout.txt"
     empty = (Test-Path $cfg) -and (Test-MaskEmpty)
     # "niet actief" staat in het menu al bij Correction
     warnings = @(Get-Warnings | Where-Object { $_ -notlike "*not running*" })
     updated = (Test-Path "$dest\trusted.txt") -and -not (Test-Trusted) }
}

function Get-Next($s) {
  # welke regel bij openen geselecteerd is, en een eventuele waarschuwing
  if ($s.updated) { return "test", "Windows was updated. Run the colour test again." }
  if ($s.locked) { return "unlock", "DWM crashed earlier. Check the log, then clear the lockout." }
  if ($s.watcher) { return "tune", "" }
  $built = "$here\build\dwm_demura.dll"
  if (-not (Test-Path $dll) -and -not (Test-Path $built)) { return "build", "" }
  # mislukte test of opnieuw gebouwde DLL: eerst (weer) testen
  try { Assert-Tested } catch { return "test", "" }
  if ($s.empty) { return "mask", "" }
  return "start", ""
}

$allItems = @(
  @("1","SETUP","Build DLL","build"),
  @("2","SETUP","Colour test","test"),
  @("M","SETUP","New mask","mask"),
  @("3","USE","Start","start"),
  @("4","USE","Tune strength","tune"),
  @("5","USE","Stop","stop"),
  @("6","SYSTEM","Enable autostart","autoon"),
  @("7","SYSTEM","Disable autostart","autooff"),
  @("8","SYSTEM","Clear crash lockout","unlock"),
  @("G","SYSTEM","Excluded games","games"),
  @("9","SYSTEM","Uninstall","uninstall"),
  @("0","SYSTEM","Exit","exit"))

# alleen tonen wat nu iets doet
function Get-Items($s) {
  $running = $s.watcher -or $s.loaded
  $allItems | Where-Object {
    switch ($_[3]) {
      "start"   { -not $running }
      "stop"    { $running }
      "autoon"  { -not $s.auto }
      "autooff" { $s.auto }
      "unlock"  { $s.locked }
      default   { $true }
    }
  }
}

function Show-Screen($s, $sel, $next, $items) {
  [Console]::SetCursorPosition(0, 0)
  Line
  Line ("   " + (Paint "BANDING COMPENSATION" "White") + "   " + (Paint " TANDEM WOLED " "Black" "Cyan"))
  Line
  foreach ($p in @(@("Correction",$s.loaded,"  ON  ","  OFF "), @("Autostart",$s.auto,"  ON  ","  OFF "))) {
    $pill = if ($p[1]) { Paint $p[2] "Black" "Green" } else { Paint $p[3] "White" "Red" }
    Line ("   " + (Paint ("{0,-14}" -f $p[0]) "White") + $pill)
  }
  if ($s.locked) { Line ("   " + (Paint " Locked out after a DWM crash " "White" "Red")) }
  foreach ($warning in $s.warnings) { Line ("   " + (Paint $warning "Yellow")) }
  $group = ""
  for ($i = 0; $i -lt $items.Count; $i++) {
    $it = $items[$i]
    if ($it[1] -ne $group) { $group = $it[1]; Line; Line ("   " + (Paint $group "Cyan")) }
    $row = "  {0}   {1,-26}" -f $it[0], $it[2]
    if ($i -eq $sel) { Line (" " + (Bar 1) + " " + (Paint $row "Black" "White")) }
    else { Line ("   " + (Paint $row "White")) }
  }
  Line
  if ($s.locked -or $s.updated) { Line ("   " + (Paint $next[1] "Yellow")) }
  Write-Host "$($Esc)[J" -NoNewline   # rest van een vorig scherm wissen
}

function Show-Menu {
  $Host.UI.RawUI.WindowTitle = "WOLED Banding Compensation"
  $sel = -1
  while ($true) {
    try { Wait-Page; $s = Get-State; $next = Get-Next $s }
    catch {
      Write-Log "status: $_"; Say "Cannot read the status: $_" Red; Say "Press a key to retry, Esc to quit."
      if ("$((Read-Key).Key)" -eq "Escape") { return }
      continue
    }
    $items = @(Get-Items $s)
    if ($sel -lt 0 -or $sel -ge $items.Count) { $sel = -1; for ($i = 0; $i -lt $items.Count; $i++) { if ($items[$i][3] -eq $next[0]) { $sel = $i } }; $sel = [Math]::Max($sel, 0) }
    $run = $null
    Clear-Host; [Console]::CursorVisible = $false
    while ($null -eq $run) {
      Show-Screen $s $sel $next $items
      $k = Read-Key
      switch ("$($k.Key)") {
        "UpArrow"   { $sel = ($sel + $items.Count - 1) % $items.Count }
        "DownArrow" { $sel = ($sel + 1) % $items.Count }
        "Enter"     { $run = $sel }
        "Escape"    { [Console]::CursorVisible = $true; return }
        default     { for ($i = 0; $i -lt $items.Count; $i++) { if ($items[$i][0] -eq "$($k.KeyChar)") { $run = $i; $sel = $i } } }
      }
    }
    $action = $items[$run][3]
    if ($action -eq "exit") { [Console]::CursorVisible = $true; return }
    Clear-Host; Write-Host ""; Write-Host ("   " + (Paint (" " + $items[$run][2].ToUpper() + " ") "Black" "Cyan")); Write-Host ""
    try {
      Invoke-Action $action | ForEach-Object { Say $_ }
      if ($action -in "mask","tune","games") { $sel = -1; continue }   # meteen naar het wachtscherm
      Write-Host ""
      [void](Read-Key 10 "Any key to go back")
      $sel = -1
    } catch {
      Write-Log "${action}: $_"
      Write-Host ""; Show-Result $false "$_"; Write-Host ""
      [void](Read-Key 10 "Any key to go back")
    }
  }
}

if ($MyInvocation.InvocationName -eq ".") { return }   # tests laden alleen de functies
[Diagnostics.Process]::EnterDebugMode()
if ($cmd -notin "watch","testguard","tune","mask") { Initialize-Console }
try {
  switch ($cmd) {
    "menu"  { Show-Menu }
    "watch" { Watch }
    "testguard" { Undo-Test $id }
    "tune"  { Tune }
    "mask"  { Tune "generate.html" }
    default { Invoke-Action $cmd }
  }
} catch {
  Write-Log "${cmd}: $_"
  if ($cmd -eq "menu") { Write-Host "$_" -ForegroundColor Red; [void](Read-Host "Press Enter to close") }
  exit 1
}
