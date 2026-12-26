# WOLED Near-Black Banding Compensation for Windows (no Python)

Software demura for OLED monitors with banding near black. You photograph a flat dark grey screen, the browser builds a mask of *your* panel, and a shader inside the Windows Desktop Window Manager (DWM) compensates it system-wide.

This is a fork of a project for the Gigabyte MO27Q28G, which builds on [dwm_lut](https://github.com/ledoge/dwm_lut). It reduces banding; it does not remove it.

> [!WARNING]
> This injects a DLL into `dwm.exe` and hooks undocumented Windows internals. Anti-cheat software may flag a modified DWM. A Windows update can break it. Use at your own risk.

## What differs from upstream

- **No Python.** Control, tuning server and mask generation use PowerShell and the browser.
- **Windows 11 26H2 (build 26300)** is accepted, with a new `COverlayContext::Present` signature.
- **One menu** (`banding.cmd`) for building, testing, starting, tuning and uninstalling.
- **Mask generator** in the browser, with a photo guide and manual corner correction.
- **New tuning screen:** typed values, SDR brightness conversion, reset and Finish.
- **Safer start:** requires a passed colour test for the current `dwmcore.dll`.
- **Removed:** the Ctrl+Alt+Shift+F11 hotkey and the Python analysis tools.

## Status

| Part | State |
|---|---|
| DLL hook on build 26300 | Confirmed working on one MO27Q28G |
| Upstream target, 25H2 build 26200.9457 | Not retested; the `Present` signature was replaced, so it will probably not load |
| Later menu, tuning and mask generator changes | Not yet verified on Windows |
| Mask calculation in JavaScript | 0.95 correlation with the Python-generated mask on one photo set |

## Requirements

- Windows 11 build 26300
- 2560×1440 panel
- Visual Studio 2022 Build Tools with **Desktop development with C++**:

```
winget install -e --id Microsoft.VisualStudio.2022.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

MinHook is included in `third_party/minhook`.

## Getting started

Run `banding.cmd`, then:

1. **Build DLL**
2. **Colour test:** the red and blue blocks must swap colours.
3. **Start**
4. **New mask (M):** required unless this is the panel the included `demura/mask.f32` was made from. Every panel is different.
5. **Tune strength**

## Menu

| Key | Action |
|---|---|
| 1 | Build DLL |
| 2 | Colour test |
| 3 | Start |
| 4 | Tune strength |
| 5 | Stop |
| 6 / 7 | Enable / disable autostart |
| 8 | Clear crash lockout |
| 9 | Uninstall |
| M | New mask |
| 0 | Exit (a running correction stays on) |

Ctrl+Alt+Shift+F12 toggles the correction.

## Making a mask

Choose **M** and follow the guide on the page: 9 to 11 JPG or PNG photos of the grey screen, taken in a dark room from different positions. Check the four corners in each photo, install the mask, then tune again. **Restore previous mask** goes one step back.

**Refine current mask** photographs the screen with the correction on and adds half of the leftover pattern to the current mask. Tune the strength first. One round is usually enough; restore the previous mask if it looks worse.

## Tuning

Pick a grey level and change the strength until the bands are least visible. Keep the window maximized, **not fullscreen**, because fullscreen bypasses DWM.

With HDR on, SDR white = 80 + 4 × the Windows *SDR content brightness* value, and is only used to label the grey levels. With HDR off, the shader also uses it during normal use.

The default curve was tuned on the original author's panel.

## Safety

- The DLL is unloaded while a known anti-cheat process is running.
- If DWM restarts while the DLL is loaded, loading is blocked until you clear the lockout.
- After `dwmcore.dll` changes, run the colour test again.
- The autostart script runs from `C:\Program Files\WoledDemura`.
- Installed files are in `C:\Windows\Temp\demura`; only `config.txt` and the log are writable without admin rights (the log by DWM).

**Uninstall (9)** removes the autostart task, the loaded DLL and both folders above. Delete the download folder yourself.

## Limitations

- Pixel shift moves the picture, so the mask is averaged and loses sharpness.
- The mask is measured at one grey level.
- One 2560×1440 display size is supported.
- True exclusive-fullscreen applications bypass DWM.

## Credits and license

- The original WOLED banding compensation project (`arclant/woled-banding-compensation`)
- [dwm_lut](https://github.com/ledoge/dwm_lut) by ledoge, [lauralex](https://github.com/lauralex/dwm_lut) and [0x401gg](https://github.com/0x401gg/dwm_lut-windows-25h2)
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (BSD 2-Clause)
- Blue-noise texture from [Moments in Graphics](http://momentsingraphics.de/BlueNoise.html)

Licensed under the **GNU GPL v3.0** (see [LICENSE](LICENSE)).
