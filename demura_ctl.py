"""Controller for dwm_demura.dll (panel banding correction inside DWM).

Must run as Administrator. Commands:
  install            copy DLL, mask and config to %SYSTEMROOT%\\Temp\\demura with locked-down ACLs
  inject [--untested]  load the DLL into dwm.exe (refuses unknown dwmcore.dll versions unless --untested)
  eject              unload the DLL from dwm.exe
  trust              mark the current dwmcore.dll version as tested and working
  status             show injection state, dwmcore version and lockout state
  unlock             clear a crash lockout after you have checked what happened
  watch              stay running: inject, auto-eject while anti-cheat runs, detect DWM crashes,
                     Ctrl+Alt+Shift+F12 toggles the correction, Ctrl+Alt+Shift+F11 toggles forced
                     DWM composition (fullscreen apps corrected vs. lowest latency)
  stop               ask a running watcher to unload the DLL and exit (and unload it anyway)
  autostart on|off   run "watch" at logon (Task Scheduler, highest privileges, 30 s delay)

Safety model:
- dwmcore.dll is hashed; injection is refused unless that exact file was marked with "trust".
  A Windows update therefore disables the correction instead of risking DWM.
- If dwm.exe restarts while the DLL is loaded, that is treated as a crash: the controller locks
  itself out (no re-injection, autostart stays but does nothing) until "unlock" is run.
- The DLL folder is writable by Administrators/SYSTEM only (DWM gets read access), so no
  unprivileged process can swap the code DWM loads. config.txt alone is user-writable, for tuning.
"""
import ctypes
import ctypes.wintypes as wt
import hashlib
import json
import os
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
STATE_FILE = HERE / "demura_state.json"
SETTINGS_FILE = HERE / "demura_settings.json"
SRC_DLL = HERE / "build" / "dwm_demura.dll"
SRC_DIR = HERE / "demura"
SYSROOT = Path(os.environ.get("SYSTEMROOT", r"C:\Windows"))
DEST_DIR = SYSROOT / "Temp" / "demura"
DLL_NAME = "dwm_demura.dll"
LOG_FILE = DEST_DIR / "dwm_demura.log"
LOG_PATH_FILE = SYSROOT / "Temp" / "dwm_lut_log_path.txt"   # read by the DLL to find its log path
DWMCORE = SYSROOT / "System32" / "dwmcore.dll"
TASK_NAME = "WOLED Demura"

DEFAULT_SETTINGS = {
    # process names (lower case) of anti-cheat components; the DLL is unloaded while any runs
    "anticheat_processes": [
        "vgc.exe",                       # Riot Vanguard
        "easyanticheat.exe", "easyanticheat_eos.exe",
        "beservice.exe", "beservice_x64.exe",   # BattlEye
        "eaanticheat.gameservice.exe",   # EA Javelin
        "faceitservice.exe", "faceit.exe",
        "gamemon.exe", "gamemon64.exe",  # nProtect GameGuard
        "sguard64.exe",                  # Tencent ACE
        "pnkbstra.exe",                  # PunkBuster
    ],
    "anticheat_grace_seconds": 15,       # wait this long after anti-cheat exits before re-injecting
    "poll_seconds": 2,
    # keep a 1-px, nearly transparent topmost window while the correction is loaded, so fullscreen
    # apps cannot take the independent-flip path that bypasses DWM (and with it the correction)
    "force_composition": True,
}

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
adv = ctypes.WinDLL("advapi32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)
user32 = ctypes.WinDLL("user32", use_last_error=True)

# create thread | vm operation | vm read | vm write | query information: what injection needs
PROCESS_INJECT = 0x0002 | 0x0008 | 0x0010 | 0x0020 | 0x0400
MEM_COMMIT_RESERVE = 0x3000
MEM_RELEASE = 0x8000
PAGE_READWRITE = 0x04
TH32CS_SNAPPROCESS = 0x2
LIST_MODULES_ALL = 0x3

k32.OpenProcess.restype = wt.HANDLE
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.GetCurrentProcess.restype = wt.HANDLE
k32.CloseHandle.argtypes = [wt.HANDLE]
k32.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
k32.Process32FirstW.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.Process32NextW.argtypes = [wt.HANDLE, ctypes.c_void_p]
adv.OpenProcessToken.argtypes = [wt.HANDLE, wt.DWORD, ctypes.POINTER(wt.HANDLE)]
adv.LookupPrivilegeValueW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p]
adv.AdjustTokenPrivileges.argtypes = [wt.HANDLE, wt.BOOL, ctypes.c_void_p, wt.DWORD, ctypes.c_void_p, ctypes.c_void_p]
k32.VirtualAllocEx.restype = ctypes.c_void_p
k32.VirtualAllocEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wt.DWORD, wt.DWORD]
k32.VirtualFreeEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wt.DWORD]
k32.WriteProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
k32.CreateRemoteThread.restype = wt.HANDLE
k32.CreateRemoteThread.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_void_p,
                                   wt.DWORD, ctypes.c_void_p]
k32.GetModuleHandleW.restype = wt.HMODULE
k32.GetProcAddress.restype = ctypes.c_void_p
k32.GetProcAddress.argtypes = [wt.HMODULE, ctypes.c_char_p]
k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.GetExitCodeThread.argtypes = [wt.HANDLE, ctypes.POINTER(wt.DWORD)]
psapi.EnumProcessModulesEx.argtypes = [wt.HANDLE, ctypes.POINTER(ctypes.c_void_p), wt.DWORD,
                                       ctypes.POINTER(wt.DWORD), wt.DWORD]
psapi.GetModuleBaseNameW.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.LPWSTR, wt.DWORD]


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ProcessID", wt.DWORD),
                ("th32DefaultHeapID", ctypes.c_void_p), ("th32ModuleID", wt.DWORD), ("cntThreads", wt.DWORD),
                ("th32ParentProcessID", wt.DWORD), ("pcPriClassBase", ctypes.c_long), ("dwFlags", wt.DWORD),
                ("szExeFile", ctypes.c_wchar * 260)]


# ---- small helpers ---------------------------------------------------------------------------

def load_json(path, default):
    try:
        return {**default, **json.loads(path.read_text(encoding="utf-8"))}
    except (OSError, ValueError):
        return dict(default)


def save_json(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False), encoding="utf-8")


def boot_id():
    """Boot time rounded to the minute; changes on every reboot."""
    k32.GetTickCount64.restype = ctypes.c_ulonglong
    return int((time.time() - k32.GetTickCount64() / 1000) // 60)


def state():
    st = load_json(STATE_FILE, {"trusted_dwmcore": [], "injected_pid": None, "injected_boot": None,
                                "lockout": None, "manual_off": False, "stop_requested": False})
    # a pid recorded in an earlier boot says nothing about this one (and must not look like a crash)
    if st["injected_pid"] and st["injected_boot"] != boot_id():
        st["injected_pid"] = None
    return st


def settings():
    s = load_json(SETTINGS_FILE, DEFAULT_SETTINGS)
    if not SETTINGS_FILE.exists():
        save_json(SETTINGS_FILE, s)
    return s


def log(msg):
    line = f"{time.strftime('%Y-%m-%d %H:%M:%S')}  {msg}"
    print(line)
    try:
        with open(HERE / "demura_ctl.log", "a", encoding="utf-8") as f:
            f.write(line + "\n")
    except OSError:
        pass


def notify(msg):
    """Non-blocking message box so the watcher keeps running."""
    threading.Thread(target=lambda: user32.MessageBoxW(None, msg, "WOLED Demura", 0x40 | 0x10000 | 0x40000),
                     daemon=True).start()


def is_admin():
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except OSError:
        return False


def dwmcore_hash():
    return hashlib.sha256(DWMCORE.read_bytes()).hexdigest()


def enable_debug_privilege():
    class LUID(ctypes.Structure):
        _fields_ = [("LowPart", wt.DWORD), ("HighPart", wt.LONG)]

    class TOKEN_PRIVILEGES(ctypes.Structure):
        _fields_ = [("PrivilegeCount", wt.DWORD), ("Luid", LUID), ("Attributes", wt.DWORD)]

    token = wt.HANDLE()
    if not adv.OpenProcessToken(k32.GetCurrentProcess(), 0x20 | 0x8, ctypes.byref(token)):
        return False
    luid = LUID()
    ok = adv.LookupPrivilegeValueW(None, "SeDebugPrivilege", ctypes.byref(luid))
    if ok:
        tp = TOKEN_PRIVILEGES(1, luid, 0x2)
        ok = adv.AdjustTokenPrivileges(token, False, ctypes.byref(tp), 0, None, None)
        ok = ok and ctypes.get_last_error() == 0   # ERROR_NOT_ALL_ASSIGNED also returns TRUE
    k32.CloseHandle(token)
    return bool(ok)


def processes():
    """[(pid, lower-case exe name, session id or None if it cannot be queried)]"""
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    out = []
    entry = PROCESSENTRY32W()
    entry.dwSize = ctypes.sizeof(entry)
    ok = k32.Process32FirstW(snap, ctypes.byref(entry))
    while ok:
        sid = wt.DWORD()
        ok_sid = k32.ProcessIdToSessionId(entry.th32ProcessID, ctypes.byref(sid))
        out.append((entry.th32ProcessID, entry.szExeFile.lower(), sid.value if ok_sid else None))
        ok = k32.Process32NextW(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return out


def my_dwm_pid():
    """dwm.exe of this session. DWM's session id is not always queryable; with a single dwm.exe
    (the normal single-user case) that one is ours."""
    sid = wt.DWORD()
    k32.ProcessIdToSessionId(k32.GetCurrentProcessId(), ctypes.byref(sid))
    dwms = [(pid, s) for pid, name, s in processes() if name == "dwm.exe"]
    for pid, s in dwms:
        if s == sid.value:
            return pid
    if len(dwms) == 1:
        return dwms[0][0]
    return None


def find_module(hproc, name):
    mods = (ctypes.c_void_p * 1024)()
    needed = wt.DWORD()
    if not psapi.EnumProcessModulesEx(hproc, mods, ctypes.sizeof(mods), ctypes.byref(needed), LIST_MODULES_ALL):
        return None
    buf = ctypes.create_unicode_buffer(260)
    for i in range(min(needed.value // ctypes.sizeof(ctypes.c_void_p), 1024)):
        if mods[i] and psapi.GetModuleBaseNameW(hproc, mods[i], buf, 260) and buf.value.lower() == name.lower():
            return mods[i]
    return None


def remote_call(hproc, func_name, arg_ptr):
    fn = k32.GetProcAddress(k32.GetModuleHandleW("kernel32.dll"), func_name)
    th = k32.CreateRemoteThread(hproc, None, 0, fn, arg_ptr, 0, None)
    if not th:
        raise OSError(f"CreateRemoteThread failed: {ctypes.get_last_error()}")
    k32.WaitForSingleObject(th, 10000)
    code = wt.DWORD()
    k32.GetExitCodeThread(th, ctypes.byref(code))
    k32.CloseHandle(th)
    return code.value


# ---- commands --------------------------------------------------------------------------------

def icacls(path, *args):
    subprocess.run(["icacls", str(path), *args], check=True, capture_output=True)


def cmd_install():
    if not SRC_DLL.exists():
        sys.exit(f"missing {SRC_DLL} — build the DLL first")
    if is_loaded():
        sys.exit("the DLL is currently loaded in DWM; run eject first")
    DEST_DIR.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(SRC_DLL, DEST_DIR / DLL_NAME)
    shutil.copyfile(SRC_DIR / "mask.f32", DEST_DIR / "mask.f32")
    if not (DEST_DIR / "config.txt").exists():
        shutil.copyfile(SRC_DIR / "config.txt", DEST_DIR / "config.txt")
    LOG_FILE.touch()
    LOG_PATH_FILE.write_text(str(LOG_FILE), encoding="ascii")

    # Folder and code: Administrators + SYSTEM full, DWM (Window Manager Group) read/execute.
    user = os.environ.get("USERNAME", "")
    icacls(DEST_DIR, "/inheritance:r", "/grant:r", "*S-1-5-32-544:(OI)(CI)F", "*S-1-5-18:(OI)(CI)F",
           "*S-1-5-90-0:(OI)(CI)RX", f"{user}:(OI)(CI)RX")
    for f in DEST_DIR.iterdir():
        icacls(f, "/reset")
    icacls(DEST_DIR / "config.txt", "/grant", f"{user}:M")      # tuning without admin
    icacls(LOG_FILE, "/grant", "*S-1-5-90-0:M")                 # DWM writes its log here
    icacls(LOG_PATH_FILE, "/grant", "*S-1-5-90-0:R")
    log(f"installed to {DEST_DIR}")


def is_loaded():
    pid = my_dwm_pid()
    if pid is None:
        return False
    h = k32.OpenProcess(PROCESS_INJECT, False, pid)
    if not h:
        return False
    try:
        return find_module(h, DLL_NAME) is not None
    finally:
        k32.CloseHandle(h)


def inject(untested=False):
    st = state()
    if st["lockout"]:
        log(f"refusing to inject: locked out since {st['lockout']} (run 'unlock' after checking)")
        return False
    h256 = dwmcore_hash()
    if h256 not in st["trusted_dwmcore"] and not untested:
        log("refusing to inject: this dwmcore.dll version has not been tested (Windows update?). "
            "Test once with 'inject --untested', then run 'trust' if everything looks right.")
        notify("The DWM version changed (Windows update?), so the correction was not loaded.\n"
               "Test it once with first_run.cmd, then run 'demura_ctl.py trust'.")
        return False
    pid = my_dwm_pid()
    if pid is None:
        log("dwm.exe not found")
        return False
    h = k32.OpenProcess(PROCESS_INJECT, False, pid)
    if not h:
        log(f"OpenProcess(dwm) failed: {ctypes.get_last_error()}")
        return False
    try:
        if find_module(h, DLL_NAME):
            log("already loaded")
            st["injected_pid"] = pid
            st["injected_boot"] = boot_id()
            save_json(STATE_FILE, st)
            return True
        path = str(DEST_DIR / DLL_NAME).encode("utf-16-le") + b"\0\0"
        mem = k32.VirtualAllocEx(h, None, len(path), MEM_COMMIT_RESERVE, PAGE_READWRITE)
        k32.WriteProcessMemory(h, mem, path, len(path), None)
        # record the pid first: if DWM dies during DllMain, the watcher still sees it as our crash
        st["injected_pid"] = pid
        st["injected_boot"] = boot_id()
        save_json(STATE_FILE, st)
        remote_call(h, b"LoadLibraryW", mem)
        k32.VirtualFreeEx(h, mem, 0, MEM_RELEASE)
        if find_module(h, DLL_NAME):
            log(f"injected into dwm.exe pid {pid}")
            return True
        st["injected_pid"] = None
        save_json(STATE_FILE, st)
        log(f"the DLL declined to load (signatures not found or config/mask missing) — see {LOG_FILE}")
        return False
    finally:
        k32.CloseHandle(h)


def eject():
    st = state()
    pid = my_dwm_pid()
    ok = True
    if pid is not None:
        h = k32.OpenProcess(PROCESS_INJECT, False, pid)
        if h:
            try:
                base = find_module(h, DLL_NAME)
                if base:
                    remote_call(h, b"FreeLibrary", base)
                    ok = find_module(h, DLL_NAME) is None
                    log("ejected" if ok else "FreeLibrary did not unload the DLL")
            finally:
                k32.CloseHandle(h)
    if ok:
        st["injected_pid"] = None
        save_json(STATE_FILE, st)
    return ok


def cmd_trust():
    st = state()
    h256 = dwmcore_hash()
    if h256 not in st["trusted_dwmcore"]:
        st["trusted_dwmcore"].append(h256)
        save_json(STATE_FILE, st)
    log(f"trusted dwmcore.dll sha256 {h256[:16]}…")


def cmd_status():
    st = state()
    h256 = dwmcore_hash()
    print(f"dwmcore.dll   : {h256[:16]}…  {'trusted' if h256 in st['trusted_dwmcore'] else 'NOT tested'}")
    print(f"dwm.exe pid   : {my_dwm_pid()}")
    print(f"DLL loaded    : {is_loaded()}")
    print(f"lockout       : {st['lockout']}")
    print(f"manual off    : {st['manual_off']}")
    print(f"install folder: {DEST_DIR}  ({'present' if (DEST_DIR / DLL_NAME).exists() else 'missing'})")


def cmd_autostart(on):
    if on:
        exe = Path(sys.executable).with_name("pythonw.exe")
        exe = exe if exe.exists() else Path(sys.executable)
        subprocess.run(["schtasks", "/Create", "/F", "/TN", TASK_NAME, "/SC", "ONLOGON", "/RL", "HIGHEST",
                        "/DELAY", "0000:30", "/TR", f'"{exe}" "{Path(__file__).resolve()}" watch'], check=True)
        log("autostart enabled")
    else:
        subprocess.run(["schtasks", "/Delete", "/F", "/TN", TASK_NAME], check=False)
        log("autostart disabled")


class CompositionPin:
    """1x1 topmost, click-through, alpha 1/255 window in the bottom-right corner. Any other visible
    window on the monitor stops DWM from promoting a fullscreen swap chain to independent flip."""

    WNDPROC = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)

    def __init__(self):
        user32.DefWindowProcW.restype = ctypes.c_ssize_t
        user32.DefWindowProcW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
        user32.CreateWindowExW.restype = wt.HWND
        user32.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ctypes.c_int, ctypes.c_int,
                                           ctypes.c_int, ctypes.c_int, wt.HWND, wt.HMENU, wt.HINSTANCE, wt.LPVOID]
        user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                        wt.UINT]
        user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
        user32.SetLayeredWindowAttributes.argtypes = [wt.HWND, wt.COLORREF, wt.BYTE, wt.DWORD]
        self._proc = self.WNDPROC(lambda h, m, w, l: user32.DefWindowProcW(h, m, w, l))   # keep alive

        class WNDCLASSW(ctypes.Structure):
            _fields_ = [("style", wt.UINT), ("lpfnWndProc", self.WNDPROC), ("cbClsExtra", ctypes.c_int),
                        ("cbWndExtra", ctypes.c_int), ("hInstance", wt.HINSTANCE), ("hIcon", wt.HICON),
                        ("hCursor", wt.HANDLE), ("hbrBackground", wt.HBRUSH), ("lpszMenuName", wt.LPCWSTR),
                        ("lpszClassName", wt.LPCWSTR)]

        wc = WNDCLASSW()
        wc.lpfnWndProc = self._proc
        wc.hbrBackground = ctypes.windll.gdi32.GetStockObject(4)   # BLACK_BRUSH
        wc.lpszClassName = "WoledDemuraCompositionPin"
        user32.RegisterClassW(ctypes.byref(wc))
        ex = 0x8 | 0x80000 | 0x20 | 0x80 | 0x8000000   # TOPMOST|LAYERED|TRANSPARENT|TOOLWINDOW|NOACTIVATE
        self.hwnd = user32.CreateWindowExW(ex, wc.lpszClassName, "demura", 0x80000000, 0, 0, 1, 1,
                                           None, None, None, None)                   # WS_POPUP
        user32.SetLayeredWindowAttributes(self.hwnd, 0, 1, 0x2)                       # LWA_ALPHA 1/255
        self.shown = False

    def set(self, show):
        if show:
            x = user32.GetSystemMetrics(0) - 1                                        # primary monitor
            y = user32.GetSystemMetrics(1) - 1
            # re-assert every poll: a fullscreen app may have raised itself above us
            user32.SetWindowPos(self.hwnd, wt.HWND(-1), x, y, 1, 1, 0x10 | 0x40)       # NOACTIVATE|SHOWWINDOW
        elif self.shown:
            user32.ShowWindow(self.hwnd, 0)
        self.shown = show


def cmd_watch():
    cfg = settings()
    anticheat = set(n.lower() for n in cfg["anticheat_processes"])
    HOTKEY_ID, MOD = 1, 0x1 | 0x2 | 0x4 | 0x4000   # Alt+Ctrl+Shift, no repeat
    if not user32.RegisterHotKey(None, HOTKEY_ID, MOD, 0x7B):   # F12
        log("could not register Ctrl+Alt+Shift+F12 (in use?)")
    PIN_HOTKEY_ID = 2
    if not user32.RegisterHotKey(None, PIN_HOTKEY_ID, MOD, 0x7A):   # F11
        log("could not register Ctrl+Alt+Shift+F11 (in use?)")
    pin = CompositionPin()
    force_composition = bool(cfg["force_composition"])
    last_ac_seen = 0.0
    suspended_for_ac = False
    log("watch started")
    msg = wt.MSG()
    next_poll = 0.0
    while True:
        # hotkey: toggle manual off
        k32.Sleep(100)
        while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
            if msg.message == 0x0312 and msg.wParam == HOTKEY_ID:
                st = state()
                st["manual_off"] = not st["manual_off"]
                save_json(STATE_FILE, st)
                if st["manual_off"]:
                    eject()
                    notify("Correction off (Ctrl+Alt+Shift+F12 turns it back on)")
                else:
                    notify("Correction on" if inject() else "Could not turn the correction on, see demura_ctl.log")
                next_poll = 0.0
            elif msg.message == 0x0312 and msg.wParam == PIN_HOTKEY_ID:
                force_composition = not force_composition
                log(f"force composition {'on' if force_composition else 'off'}")
                notify("Fullscreen apps are corrected too (DWM composition forced)" if force_composition
                       else "Fullscreen apps are not corrected (lowest latency)")
                next_poll = 0.0
            else:
                user32.TranslateMessage(ctypes.byref(msg))
                user32.DispatchMessageW(ctypes.byref(msg))
        if time.time() < next_poll:
            continue
        next_poll = time.time() + cfg["poll_seconds"]

        st = state()
        if st["stop_requested"]:
            pin.set(False)
            eject()
            st = state()
            st["stop_requested"] = False
            save_json(STATE_FILE, st)
            log("watch stopped on request")
            return
        if st["lockout"]:
            pin.set(False)
            continue
        procs = processes()
        dwm = my_dwm_pid()

        # crash detection: DWM restarted underneath a loaded DLL
        if st["injected_pid"] and st["injected_pid"] != dwm:
            st["lockout"] = time.strftime("%Y-%m-%d %H:%M:%S")
            st["injected_pid"] = None
            save_json(STATE_FILE, st)
            log("dwm.exe restarted while the DLL was loaded — locking out")
            notify("DWM restarted while the correction was loaded, so it has been disabled.\n"
                   "Once you know why, run 'demura_ctl.py unlock'.")
            continue

        ac_running = sorted({name for _, name, _ in procs if name in anticheat})
        if ac_running:
            last_ac_seen = time.time()
            if st["injected_pid"]:
                log(f"anti-cheat detected ({', '.join(ac_running)}) — ejecting")
                eject()
                suspended_for_ac = True
            pin.set(False)
            continue
        if suspended_for_ac and time.time() - last_ac_seen < cfg["anticheat_grace_seconds"]:
            continue
        suspended_for_ac = False

        if not st["manual_off"] and not st["injected_pid"]:
            inject()
        pin.set(force_composition and bool(state()["injected_pid"]))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    if not is_admin():
        sys.exit("run this from an Administrator terminal")
    if not enable_debug_privilege():
        log("warning: could not enable SeDebugPrivilege; opening dwm.exe may fail")
    cmd, args = sys.argv[1], sys.argv[2:]
    if cmd == "install":
        cmd_install()
    elif cmd == "inject":
        sys.exit(0 if inject(untested="--untested" in args) else 1)
    elif cmd == "eject":
        sys.exit(0 if eject() else 1)
    elif cmd == "trust":
        cmd_trust()
    elif cmd == "status":
        cmd_status()
    elif cmd == "unlock":
        st = state()
        st["lockout"] = None
        st["injected_pid"] = None
        save_json(STATE_FILE, st)
        log("lockout cleared")
    elif cmd == "watch":
        st = state()
        st["stop_requested"] = False   # a stale request must not end a fresh watcher
        save_json(STATE_FILE, st)
        cmd_watch()
    elif cmd == "stop":
        st = state()
        st["stop_requested"] = True
        save_json(STATE_FILE, st)
        time.sleep(4)                  # watcher polls every 2 s
        eject()                        # in case no watcher was running
    elif cmd == "autostart" and args in (["on"], ["off"]):
        cmd_autostart(args[0] == "on")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
