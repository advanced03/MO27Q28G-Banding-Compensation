"""Turn a ratio.npy from analyze_capture.py into the mask the DWM shader reads.

Usage: python make_dwm_mask.py [--ratio analysis/ratio.npy] [--offset-x 0] [--offset-y 0] [--robust 10]
                               [--blur 2] [--edge-taper 24] [--out demura/mask.f32]

  offset  = where the panel pattern sits relative to the capture, in px. The monitor's pixel shift
            moves the whole picture by several px over time; centre the offset in the range you
            have observed (compare captures taken at different times).
  robust  = the mask is averaged over +-R px so that, wherever pixel shift has moved the picture,
            the correction never leaves sharp mis-registered edges. Bigger R = safer but weaker.
Output: raw little-endian float32, SCREEN_H rows of SCREEN_W values of ln(relative luminance).
"""
import argparse
from pathlib import Path

import numpy as np
from scipy import ndimage

SCREEN_W, SCREEN_H = 2560, 1440


def main():
    ap = argparse.ArgumentParser()
    # defaults: on the author's MO27Q28G the pixel-shift positions observed over a day spanned about
    # -8..+7 px around the multi-angle capture, so it is used unshifted and averaged over +-10 px.
    ap.add_argument("--ratio", default="analysis/ratio.npy")
    ap.add_argument("--offset-x", type=float, default=0)
    ap.add_argument("--offset-y", type=float, default=0)
    ap.add_argument("--robust", type=int, default=10)
    ap.add_argument("--blur", type=float, default=2)
    ap.add_argument("--edge-taper", type=int, default=24,
                    help="fade the correction to 0 over this many px at the screen edges, where edge "
                         "detection errors make the measurement least reliable")
    ap.add_argument("--out", default="demura/mask.f32")
    a = ap.parse_args()

    ratio = np.load(a.ratio).astype(np.float64)
    pad_y, pad_x = (SCREEN_H - ratio.shape[0]) // 2, (SCREEN_W - ratio.shape[1]) // 2
    full = np.pad(ratio, ((pad_y, pad_y), (pad_x, pad_x)), mode="edge")
    assert full.shape == (SCREEN_H, SCREEN_W), full.shape

    # same convention as banding_test.html mode 5: screen pixel x shows mask sample x - offset
    full = ndimage.shift(full, (a.offset_y, a.offset_x), order=1, mode="nearest")
    if a.blur > 0:
        full = ndimage.gaussian_filter(full, a.blur, mode="nearest")
    if a.robust > 0:
        full = ndimage.uniform_filter(full, 2 * a.robust + 1, mode="nearest")

    lnr = np.log(np.clip(full, 0.5, 1.5))
    lnr -= np.median(lnr)   # the median pixel gets no correction
    if a.edge_taper > 0:
        ramp = lambda n: np.clip(np.minimum(np.arange(n), np.arange(n)[::-1]) / a.edge_taper, 0, 1)
        lnr *= np.outer(ramp(SCREEN_H), ramp(SCREEN_W))
    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    lnr.astype("<f4").tofile(out)
    print(f"wrote {out}  {SCREEN_W}x{SCREEN_H}  ln(r) p1..p99 = "
          f"{np.percentile(lnr, 1):+.3f}..{np.percentile(lnr, 99):+.3f}")


if __name__ == "__main__":
    main()
