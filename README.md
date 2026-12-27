# WOLED Banding Compensation for Windows
Software demura for OLED monitors with banding near black. It works by taking photos of *your* panel, generating a mask and applying this system wide inside the Windows Desktop Window Manager (DWM).

> This injects a DLL into `dwm.exe` and hooks undocumented Windows internals. Anti-cheat software may flag a modified DWM. A Windows update can break it. Use at your own risk.

## Changes I've made to this fork

- **No Python.** Control, tuning server and mask generation use PowerShell and the browser.
- **Added Windows 11 26H2 support.**
- **Improved UX:** One menu (`banding.cmd`) for building, testing, starting, tuning etc.

## Requirements

- Tandem WOLED panel, I tested this on a MO27Q28G.
- Visual Studio 2022 Build Tools with **Desktop development with C++**:

```
winget install -e --id Microsoft.VisualStudio.2022.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

## Colour test

The yellow and cyan blocks must swap colours.

## Menu

Run `banding.cmd` to open the menu.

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

No mask is included, because every panel is different. Until you make one, the correction does nothing visible.

Choose **M** and follow the guide on the page: 9 to 11 JPG or PNG photos of the grey screen, taken in a dark room from different positions. Check the four corners in each photo, install the mask, then tune again. **Restore previous mask** goes one step back.

## Refining a mask

**Refine current mask** removes part of the banding that is still visible with the correction on. Start the correction and tune the strength first, then tick the option and take new photos at the same grey level.

1. A leftover mask is calculated from the new photos, the same way as a normal mask.
2. The photos are split into two groups. If these do not agree enough, the leftover is mostly noise and nothing is changed.
3. Otherwise, per pixel: `new = old + 0.5 × leftover`. Areas that are still too bright get more correction, overcorrected areas get less.

Only half is added because a measurement is never perfect. One round is usually enough; use **Restore previous mask** if it looks worse.

## Tuning

Hold **Space** to compare with the correction off.

Pick a grey level and change the strength until the bands are least visible. Keep the window maximized, **not fullscreen**, because fullscreen bypasses DWM.

With HDR on, SDR white = 80 + 4 × the Windows *SDR content brightness* value, and is only used to label the grey levels. With HDR off, the shader also uses it during normal use.

The default curve was tuned on the original author's panel.

## Safety

- The watcher tries to unload the DLL when it sees a listed anti-cheat process (checked every 2 seconds). This is no guarantee against detection or bans, and it is not active during the colour test.
- If DWM restarts while the DLL is loaded, loading is retried after 1 minute. Three restarts within 10 minutes block loading until you clear the lockout.
- After `dwmcore.dll` changes or after rebuilding the DLL, run the colour test again. The DLL is only loaded if its hash matches the tested one.
- The autostart script runs from `C:\Program Files\WoledDemura`.
- The colour test takes ownership of the install folder and resets its permissions.
- Installed files are in `C:\Windows\Temp\demura`; only `config.txt` and the log are writable without admin rights (the log by DWM).

**Uninstall (9)** removes the autostart task, the loaded DLL and both folders above. Delete the download folder yourself.

## Limitations

- Pixel shift moves the picture, so the mask is averaged and loses sharpness.
- The mask is measured at one grey level.
- True exclusive-fullscreen applications bypass DWM. So you won't see the improvements there.

## Credits and license

- The original WOLED banding compensation project (`arclant/woled-banding-compensation`)
- [dwm_lut](https://github.com/ledoge/dwm_lut) by ledoge, [lauralex](https://github.com/lauralex/dwm_lut) and [0x401gg](https://github.com/0x401gg/dwm_lut-windows-25h2)
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (BSD 2-Clause)
- Blue-noise texture from [Moments in Graphics](http://momentsingraphics.de/BlueNoise.html)

Licensed under the **GNU GPL v3.0** (see [LICENSE](LICENSE)).
