# WOLED Near-Black Banding Compensation for Windows

A do-it-yourself **software demura** for OLED monitors that show vertical or horizontal banding
near black. You photograph a flat dark grey screen with your phone, the scripts extract the
banding pattern of *your* panel, and a pixel shader running inside the Windows Desktop Window
Manager (DWM) cancels it system-wide: desktop, browsers, videos, and fullscreen games.

It was built for a **Gigabyte MO27Q28G** (27" 1440p 280 Hz Primary RGB Tandem WOLED). The same
approach should apply to other panels with the same banding problem.

> [!WARNING]
> This injects a DLL into `dwm.exe` and hooks undocumented Windows internals. It has only been
> tested on **Windows 11 25H2 build 26200.9457**, with one monitor and an NVIDIA GPU in HDR mode.
> A Windows update can break it. The controller refuses to load on an untested DWM version, and it
> locks itself out if DWM crashes. The worst case so far is a black screen for a second or two while
> Windows restarts DWM. **Anti-cheat software may flag a modified DWM**, and the controller unloads
> the DLL whenever it sees a known anti-cheat process. Use at your own risk.

## Results

The same grey 12/255 (~0.3 nit in HDR with 80-nit SDR white), before and after compensation.
Both are hand-held phone photos. Exposure and angle differ a little, and the phone exaggerates the
contrast of both.

| Before | After |
|---|---|
| ![before](docs/before_gs12.jpg) | ![after](docs/after_gs12.jpg) |

The measured pattern of this panel: about 200 px wide columns, a few horizontal bands, and a
blocky grid where they cross. Full-size photo: [`results/`](results/).

![mask](docs/mask_v3.png)
![profiles](docs/profiles_v3.png)

The banding is clearly reduced but not removed. The main limit is the monitor's **pixel shift**:
the picture moves by roughly ±8 px or more over time, so the mask has to be averaged over that
range, which softens the sharpest band edges. See [Limitations](#limitations).

## Background

2026's Tandem WOLED monitors (Gigabyte MO27Q28G, Asus XG27AQWMG / PG27AQWP-W, LG 27GX700A, …)
show "grey banding" below about 1 nit. TFTCentral measured about 31% luminance variation at grey 8
(~0.26 nit) and only about 1.2% at grey 32 (~4.8 nit). In absolute terms that is roughly the same
~0.06–0.08 nit error at both levels, which points to drive-current error in the TFT backplane.
Firmware updates are unlikely to fix it. See TFTCentral's article *"Exploring the Grey Banding
Issue Affecting Some Tandem WOLED Panels"*.

Because the error depends strongly on brightness, **a simple overlay window cannot fix it**. An
overlay does not know what is underneath, so a fixed compensation tuned for dark content would put
inverted bands on bright content. The compensation has to read each pixel, which means doing it
where Windows composes the final frame, inside DWM.

## How it works

```
phone photos ──► analyze_capture.py ──► make_dwm_mask.py ──► mask.f32 ─┐
 (flat grey 12,     rectify each photo,    pixel-shift offset,          ├─► dwm_demura.dll in DWM:
  several camera    separate panel pattern  ±R averaging, edge taper,   │    out = in · r(x,y)^(-s(L))
  positions)        from camera falloff     ln(r) as float32            │
                                                  tune.html ──► config.txt ─┘  (hot-reloaded)
```

1. **Capture.** `banding_test.html` mode 4 shows a flat grey. Photograph it from about nine camera
   positions (left, centre and right, each high, mid and low), all within a few minutes.
2. **Analysis** (`analyze_capture.py`):
   - Finds the screen edges in each photo with sub-pixel accuracy (50% crossing between the screen
     and the bezel) and rectifies each photo to 2560×1440.
   - Splits each log-image into a **panel pattern** that is the same in every shot plus a smooth
     **camera field** per shot (a polynomial: vignetting, cos θ falloff, OLED off-axis falloff).
     The two are estimated by alternating, and the shots are median-stacked. Moving the camera
     moves the camera field but not the panel pattern, which is what makes them separable.
3. **Mask** (`make_dwm_mask.py`): applies the pixel-shift centre offset, averages over ±R px, and
   fades the outermost pixels to no compensation. It writes `ln(relative luminance)` as float32.
4. **Shader** (`dll/dllmain.cpp`): for every composed pixel it computes the luminance in nits
   (scRGB in HDR, SDR white × code value in SDR) and looks up a strength `s(L)` on a curve you tune
   by eye. It then outputs `in · r^(-s)`. Bright content gets `s = 0`, so highlights and the HDR
   calibration are untouched. The config is re-read about every 0.5 s.
5. **Tuning** (`tune_server.py` + `tune.html`): shows grey levels from about 0.1 to 3 nit, and you
   adjust the strength of each one with the arrow keys until the bands disappear.
6. **Controller** (`demura_ctl.py`): injection, unloading and the safety features below. It also
   keeps a 1×1 px, 1/255-alpha topmost window up, which stops fullscreen apps from taking the
   *independent flip* path that bypasses DWM.

## Requirements

- Windows 11 (tested: 25H2 build 26200.9457). Other builds are refused until you test and `trust` them.
- A monitor whose resolution matches the mask (the defaults assume 2560×1440).
- Python 3.10+ with `numpy scipy pillow matplotlib`.
- Visual Studio 2022 Build Tools with **Desktop development with C++** (to build the DLL).
- [MinHook](https://github.com/TsudaKageyu/minhook), cloned into `third_party/minhook`.
- Chrome or Edge (the tuning page opens as an app window).
- A phone camera. A tripod is not needed.

## Setup

```bat
pip install numpy scipy pillow matplotlib
git clone https://github.com/TsudaKageyu/minhook.git third_party\minhook
build_dll.cmd
```

### 1. Photograph your panel

1. Dark room. Stop the correction if it is running (`demura_stop.cmd`).
2. Open `banding_test.html` in a browser, press **F** (fullscreen) and **4** (capture target). Set
   **Up/Down** to the grey level where you see the banding best (12 worked here), then press **I**
   to hide the text.
3. Take about 11 photos from 9 positions, 1–1.5 m away, with the whole screen and some black
   around it in every frame. Finish within a few minutes, because pixel shift moves the picture
   over time.
4. Put them in `captures/<name>/`.

### 2. Analyse and build the mask

```bat
python analyze_capture.py captures\<name>\*.jpg --out analysis
python make_dwm_mask.py --ratio analysis\ratio.npy
```

Check `analysis/mask_2d.png` and `analysis/profiles.png`. The script prints how well each shot
agrees with the others (column-profile correlation, typically 0.86–0.97).

### 3. First run (test the hook)

1. In `demura/config.txt`, set `sdr_white_nits` (in HDR mode it is 80 + 4 × the Windows
   *SDR content brightness* slider) and `debug_swap_red_blue=1`.
2. Right-click `first_run.cmd` → **Run as administrator**. It installs the files to
   `%SYSTEMROOT%\Temp\demura` and injects the DLL into DWM.
3. **Red and blue should swap on screen.** If they do not, read
   `%SYSTEMROOT%\Temp\demura\dwm_demura.log`.
4. Set `debug_swap_red_blue=0` in `%SYSTEMROOT%\Temp\demura\config.txt` (that copy is
   user-writable) and save the file.

### 4. Tune the strength curve

```bat
python tune_server.py
```

A maximized app window opens. Use a maximized window, **not fullscreen**, because fullscreen
bypasses DWM while nothing else is on screen.

| Key | Action |
|---|---|
| Up / Down | grey level (about 0.1–3 nit) |
| Left / Right | strength ±0.05 (Shift: ±0.01) |
| C | correction on/off, for A/B comparison |
| - / + | SDR white used to label the levels |
| I | hide the text |

Start around 1 nit. On the MO27Q28G the result was 0 below 0.2 nit (texture there is not banding),
0.10 at 0.3–0.5 nit, 0.15 at 0.9–1.7 nit, and 0.10 at 3 nit.

### 5. Daily use

Right-click `finish_setup.cmd` → **Run as administrator** once. This marks the current
`dwmcore.dll` as tested. After that:

| | |
|---|---|
| `demura_start.cmd` | start the correction (asks for admin) |
| `demura_stop.cmd` | stop it and unload the DLL |
| `apply_mask.cmd [dir]` | rebuild the mask from `dir\ratio.npy` (default `analysis`) and reload |
| Ctrl+Alt+Shift+F12 | correction on/off |
| Ctrl+Alt+Shift+F11 | force DWM composition on/off (corrects fullscreen apps; off = lowest latency) |

`python demura_ctl.py autostart on` runs the watcher at every logon if you want that.

## Safety model

- **Version pinning.** `dwmcore.dll` is hashed, and injection is refused unless you have run
  `trust` for that exact file. After a Windows update the correction stays off and a message box
  tells you. Re-test with `first_run.cmd`, then `trust` again.
- **Crash lockout.** If `dwm.exe` restarts while the DLL is loaded, the watcher locks itself out
  and does not re-inject until you run `demura_ctl.py unlock`. Reboots are recognised and are not
  treated as crashes.
- **Anti-cheat.** While any process in `demura_settings.json` (Vanguard, EAC, BattlEye, EA
  Javelin, FACEIT, GameGuard, ACE, PunkBuster) is running, the DLL is unloaded. It is re-injected
  15 s after they exit.
- **File permissions.** The install folder is writable only by Administrators/SYSTEM. DWM gets read
  access, and only `config.txt` is user-writable (for tuning). Unprivileged programs therefore
  cannot swap the code that DWM loads.
- **Nothing persistent.** No driver, service or system file is modified, and a reboot always
  returns to stock.
- The fork's 25H2 `IsCandidateDirectFlipCompatible` hook is **disabled**. Its byte signature is a
  generic x64 function prologue, so the first match is not reliably the intended function.

## Limitations

- **Pixel shift** limits the gain. Larger `--robust` is safer but weaker. Turning pixel shift off
  would allow an unaveraged mask, at some burn-in risk.
- The mask is measured at one grey level and assumed to scale with brightness. Below about 0.2 nit
  the panel's grainy texture dominates and does not match the mask.
- The compensation is luminance-only: one mask for all channels, applied hue-preserving.
- Content that DWM does not re-compose keeps its previous compensation until it redraws, so config
  changes appear only after the region repaints. `tune.html` forces a repaint.
- True exclusive-fullscreen games (rare on Windows 11) still bypass DWM.
- SDR mode (Windows HDR off) is implemented but was only lightly tested. All tuning here was done
  in HDR.

## Other findings along the way

- **Lowering the refresh rate made near-black worse** on this panel. WOLED gamma depends on the
  refresh rate and the factory tuning is done at the maximum, so everything here is done at 280 Hz.
- **GPU dithering** (NVIDIA, forced with ColorControl) made no visible difference at 10 bpc. The
  steps in dark colour gradients, for example dark web backgrounds, mostly come from 8-bit
  content. OLED makes them visible because it has no black floor to hide them.
- A 9 → 10 grey step briefly overshoots (flashes) on this panel, which looks like transition
  overdrive near black. This project does not change that.

## Files

| File | Purpose |
|---|---|
| `banding_test.html` | Test patterns: dark gradient with/without dithering, ramps, per-step patches, capture target |
| `analyze_capture.py` | Photos → rectified, stacked panel pattern (`ratio.npy`, plots) |
| `make_dwm_mask.py` | `ratio.npy` → `demura/mask.f32` (offset, pixel-shift averaging, edge taper) |
| `dll/` | DWM shader DLL source (modified dwm_lut) |
| `build_dll.cmd` | Builds `build/dwm_demura.dll` |
| `demura_ctl.py` | install / inject / eject / trust / watch / stop / unlock / autostart |
| `tune_server.py`, `tune.html` | Live strength-curve tuning |
| `demura/config.txt` | Config template (the example curve is the one tuned on the author's panel) |
| `*.cmd` | Convenience wrappers: `first_run`, `finish_setup`, `demura_start`, `demura_stop`, `apply_mask` |

## Credits and license

- DWM hooking is based on [dwm_lut](https://github.com/ledoge/dwm_lut) by ledoge, the Windows 11
  24H2 port by [lauralex](https://github.com/lauralex/dwm_lut), and the 25H2 maintenance fork
  [0x401gg/dwm_lut-windows-25h2](https://github.com/0x401gg/dwm_lut-windows-25h2).
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (BSD 2-Clause). It is fetched
  separately and not included here.
- The blue-noise dither texture comes from [Moments in Graphics](http://momentsingraphics.de/BlueNoise.html),
  as used in dwm_lut.
- Background measurements: TFTCentral, RTINGS.

Because the DLL is derived from dwm_lut, this project is licensed under the **GNU GPL v3.0**
(see [LICENSE](LICENSE)).
