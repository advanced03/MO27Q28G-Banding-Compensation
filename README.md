# WOLED Banding Compensation for Windows

Software demura for OLED monitors with near-black banding. You photograph *your* panel, it builds a mask, and the mask is applied system-wide inside the Windows Desktop Window Manager (DWM).

> This injects a DLL into `dwm.exe` and hooks undocumented Windows internals. Anti-cheat software may flag it, and a Windows update can break it. Use at your own risk.

## What I changed in this fork

- No Python, only PowerShell and the browser.
- Windows 11 26H2 support.
- One menu (`banding.cmd`) for everything.
- Other resolutions than 2560×1440.

## Requirements

- A Tandem WOLED monitor. The mask follows the resolution of the main display (1920×1080, 2560×1440, 3840×2160 or 5120×2160). Only 2560×1440 is tested.
- Visual Studio 2022 Build Tools with **Desktop development with C++**:

```
winget install -e --id Microsoft.VisualStudio.2022.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

## Setup

Run `banding.cmd`, then:

1. **Build DLL** (1).
2. **Colour test** (2). The red and blue blocks must swap colours.
3. **Start** (3).
4. **New mask** (M). No mask is included, so nothing changes visibly until you make one.
5. **Tune strength** (4).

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
| 0 | Exit (the correction stays on) |

**Ctrl+Alt+Shift+F12** toggles the correction.

## Making a mask

Set the main display to its native resolution (no dual mode), choose **M** and follow the page. Take 9 to 11 photos (JPG or PNG) of the grey screen in a dark room, from different positions. Check the corners in each photo, install the mask and tune again. **Restore previous mask** goes one step back.

### Refining

Use this for banding that's still visible with the correction on. Start the correction and tune it, tick **Refine current mask** and take new photos at the same grey level.

Half of what's left is added to the mask (`new = old + 0.5 × leftover`), since a measurement is never perfect. If the photos don't agree enough, nothing changes. One round is usually enough.

## Tuning

Pick a grey level and adjust the strength until the bands are least visible. Hold **Space** to compare with the correction off. Keep the window maximized, **not fullscreen**, because fullscreen bypasses DWM.

With HDR on, SDR white is 80 + 4 × the Windows *SDR content brightness* value and only labels the grey levels. With HDR off, the correction uses it too.

The default curve was tuned on the original author's panel.

## Safety

- The watcher tries to unload the DLL when it sees a listed anti-cheat process (checked every 2 seconds). This doesn't guarantee you won't be detected or banned, and it's not active during the colour test.
- If DWM restarts with the DLL loaded, it's loaded again after 1 minute. Three restarts in 10 minutes block it until you clear the lockout.
- Run the colour test again after rebuilding the DLL or when Windows updates `dwmcore.dll`.
- Files are installed in `C:\Windows\Temp\demura`. The colour test takes ownership of this folder and resets its permissions. Without admin rights only `config.txt` is writable (and the log, by DWM).
- The autostart script runs from `C:\Program Files\WoledDemura`.

**Uninstall** (9) removes autostart, the loaded DLL and both folders. Delete the download folder yourself.

## Limitations

- Every display with the same resolution as the mask gets the correction.
- Pixel shift moves the picture, so the mask is averaged and less sharp.
- The mask is measured at one grey level.
- Exclusive fullscreen bypasses DWM, so there's no correction there.

## Credits and license

- [woled-banding-compensation](https://github.com/arclant/woled-banding-compensation) by arclant, the original project
- [dwm_lut](https://github.com/ledoge/dwm_lut) by ledoge, [lauralex](https://github.com/lauralex/dwm_lut) and [0x401gg](https://github.com/0x401gg/dwm_lut-windows-25h2)
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (BSD 2-Clause)
- Blue-noise texture from [Moments in Graphics](http://momentsingraphics.de/BlueNoise.html)

Licensed under the **GNU GPL v3.0** (see [LICENSE](LICENSE)).