"""Extract the banding pattern of the panel from phone photos.

Usage: python analyze_capture.py <shot1.jpg> [shot2.jpg ...] [--detrend poly|highpass] [--out dir]

Each shot is a hand-held photo of the mode-4 capture pattern of banding_test.html at the same dark
grey level. Shots need not be aligned: each is rectified to screen coordinates on its own, the
camera's smooth field (vignetting, cos-theta, off-axis falloff) is separated from the panel's fixed
pattern, and the shots are median-stacked so camera noise averages away. Shots from several camera
positions make the separation much better, because the camera field moves while the panel stays.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

SCREEN_W, SCREEN_H = 2560, 1440


def load_linear_luma(path):
    rgb = np.asarray(Image.open(path).convert("RGB")).astype(np.float64) / 255.0
    lin = np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4)
    return lin @ np.array([0.2126, 0.7152, 0.0722])


def screen_mask(y):
    """Largest bright blob containing the image centre = the lit screen."""
    h, w = y.shape
    small = ndimage.gaussian_filter(y, 2)
    centre = np.median(small[h // 3: 2 * h // 3, w // 3: 2 * w // 3])
    background = np.median(np.concatenate([small[: h // 20].ravel(), small[:, : w // 20].ravel()]))
    # low threshold: vignetting and off-axis falloff can leave the screen edges far dimmer than
    # the centre, while the dark room around the screen is close to zero
    mask = small > background + 0.03 * (centre - background)
    labels, _ = ndimage.label(mask)
    mask = labels == labels[h // 2, w // 2]
    return ndimage.binary_fill_holes(mask)


def fit_line(t, s):
    """Robust fit s = a*t + b (iteratively drop outliers)."""
    keep = np.ones_like(t, dtype=bool)
    for _ in range(5):
        a, b = np.polyfit(t[keep], s[keep], 1)
        r = np.abs(s - (a * t + b))
        keep = r < max(2.0, 3 * np.median(r[keep]))
    return a, b


def refine_edge(profile, rough, inward):
    """Sub-pixel edge along a 1D profile: where the level crosses halfway between the screen just
    inside the edge and the bezel just outside. Local levels make it immune to the global falloff,
    and the 50% point ignores the faint glow that spreads past the edge."""
    n = len(profile)
    at = lambda d: int(np.clip(rough + inward * d, 0, n - 1))
    seg = lambda a, b: profile[min(at(a), at(b)): max(at(a), at(b)) + 1]
    inside = np.median(seg(40, 100))
    outside = np.median(seg(-100, -50))
    half = (inside + outside) / 2
    # walk from outside to inside and take the first crossing
    for d in range(-50, 40):
        a, b = profile[at(d)], profile[at(d + 1)]
        if a < half <= b:
            return at(d) + inward * (half - a) / (b - a)  # index coords, as used by map_coordinates
    return float(rough)


def find_corners(mask, img):
    ys, xs = np.nonzero(mask)
    y0, y1, x0, x1 = ys.min(), ys.max(), xs.min(), xs.max()
    rows = np.arange(int(y0 + 0.1 * (y1 - y0)), int(y1 - 0.1 * (y1 - y0)))
    cols = np.arange(int(x0 + 0.1 * (x1 - x0)), int(x1 - 0.1 * (x1 - x0)))
    sm = ndimage.gaussian_filter(img, 1.5)
    left = np.array([refine_edge(sm[r], np.argmax(mask[r]), +1) for r in rows], float)
    right = np.array([refine_edge(sm[r], mask.shape[1] - 1 - np.argmax(mask[r, ::-1]), -1) for r in rows], float)
    top = np.array([refine_edge(sm[:, c], np.argmax(mask[:, c]), +1) for c in cols], float)
    bottom = np.array([refine_edge(sm[:, c], mask.shape[0] - 1 - np.argmax(mask[::-1, c]), -1) for c in cols], float)
    L, R = fit_line(rows, left), fit_line(rows, right)     # x = a*y + b
    T, B = fit_line(cols, top), fit_line(cols, bottom)     # y = a*x + b

    def meet(v, hz):  # vertical x=a1*y+b1, horizontal y=a2*x+b2
        a1, b1 = v; a2, b2 = hz
        y = (a2 * b1 + b2) / (1 - a1 * a2)
        return a1 * y + b1, y

    return np.array([meet(L, T), meet(R, T), meet(R, B), meet(L, B)])  # TL TR BR BL (x, y)


def homography(src, dst):
    A = []
    for (x, y), (u, v) in zip(src, dst):
        A.append([x, y, 1, 0, 0, 0, -u * x, -u * y, -u])
        A.append([0, 0, 0, x, y, 1, -v * x, -v * y, -v])
    _, _, vt = np.linalg.svd(np.array(A))
    return vt[-1].reshape(3, 3) / vt[-1, -1]


def rectify(y, corners):
    screen = np.array([[0, 0], [SCREEN_W, 0], [SCREEN_W, SCREEN_H], [0, SCREEN_H]], float)
    Hm = homography(screen, corners)  # screen -> photo
    gy, gx = np.mgrid[0:SCREEN_H, 0:SCREEN_W] + 0.5
    p = Hm @ np.stack([gx.ravel(), gy.ravel(), np.ones(gx.size)])
    px, py = p[0] / p[2], p[1] / p[2]
    return ndimage.map_coordinates(y, [py, px], order=1).reshape(SCREEN_H, SCREEN_W)


def highpass2d(img, sigma):
    """Divide out slow variation (vignetting, cos-theta, phone tone mapping, panel-wide gradients)."""
    return img / ndimage.gaussian_filter(img, sigma, mode="nearest")


def poly_surface(img, degree, step=16):
    """Least-squares 2D polynomial of total degree `degree`, fitted on a coarse grid, evaluated
    everywhere. Models what the camera adds: lens vignetting, cos-theta and off-axis falloff."""
    h, w = img.shape
    yy, xx = np.mgrid[0:h:step, 0:w:step]
    terms = [(i, j) for i in range(degree + 1) for j in range(degree + 1 - i)]

    def design(x, y):
        u, v = 2 * x / (w - 1) - 1, 2 * y / (h - 1) - 1
        return np.stack([u ** i * v ** j for i, j in terms], axis=-1)

    coef, *_ = np.linalg.lstsq(design(xx, yy).reshape(-1, len(terms)), img[::step, ::step].ravel(), rcond=None)
    gy, gx = np.mgrid[0:h, 0:w]
    return design(gx, gy) @ coef


def joint_estimate(log_shots, degree, iters=6):
    """log(photo_i) = P + C_i, P = panel pattern (same in every shot), C_i = smooth camera field of
    shot i. Alternate: C_i = poly(log_i - P), P = median_i(log_i - C_i). A smooth P component is
    indistinguishable from the C_i, so P's own polynomial part is removed (the eye barely sees it)."""
    cams = [poly_surface(l, degree) for l in log_shots]
    for it in range(iters):
        P = np.median(np.stack([l - c for l, c in zip(log_shots, cams)]), axis=0)
        P -= poly_surface(P, degree)
        cams = [poly_surface(l - P, degree) for l in log_shots]
    return P, [l - c for l, c in zip(log_shots, cams)]


def main():
    import argparse
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="+")
    ap.add_argument("--detrend", choices=["poly", "highpass"], default="poly",
                    help="poly: joint panel/camera estimate that keeps wide (200-400 px) bands; "
                         "highpass: old method, removes everything wider than ~300 px")
    ap.add_argument("--degree", type=int, default=4, help="polynomial degree of the camera field")
    ap.add_argument("--out", default="analysis")
    a = ap.parse_args()
    paths = a.paths
    out = Path(a.out)
    out.mkdir(exist_ok=True)
    m = 8         # skip the outermost pixels (edge detection is only accurate to a few px)
    slow = 150    # highpass only: px; structure wider than this is treated as non-banding

    rectified = []
    for path in paths:
        y = load_linear_luma(path)
        c = find_corners(screen_mask(y), y)
        # crop the outer edge first, otherwise the blur drags the black bezel into the edges
        rectified.append(rectify(y, c)[m:-m, m:-m])
        print(f"{path}: corners TL TR BR BL = {np.round(c, 1).tolist()}")

    if a.detrend == "highpass":
        shots = [highpass2d(r, slow) for r in rectified]
    else:
        logs = [np.log(np.maximum(r, 1e-6)) for r in rectified]
        P, per_shot = joint_estimate(logs, a.degree)
        shots = [np.exp(s) for s in per_shot]

    # consistency between shots: real panel structure repeats, camera noise does not
    cols = [np.median(s, axis=0) for s in shots]
    cc = np.corrcoef(cols)
    print("column-profile correlation with the other shots (mean):")
    for p, row in zip(paths, cc):
        print(f"  {p}: {(row.sum() - 1) / (len(row) - 1):.2f}")

    stack = np.median(np.stack(shots), axis=0)
    stack /= np.median(stack)
    np.save(out / "ratio.npy", stack.astype(np.float32))

    inner = stack
    col = np.median(inner, axis=0)          # m(x): vertical banding
    row = np.median(inner / col, axis=1)    # n(y): horizontal banding after removing m(x)
    sep = np.outer(row, col)
    resid = inner / sep                     # what the separable model does not explain
    span = lambda v: 100 * (np.percentile(v, 98) - np.percentile(v, 2))
    print(f"m(x) columns : p2-p98 span {span(col):.1f}%  std {100 * col.std():.2f}%")
    print(f"n(y) rows    : p2-p98 span {span(row):.1f}%  std {100 * row.std():.2f}%")
    sm = ndimage.gaussian_filter(inner, 4)
    print(f"2D (blur 4px): std {100 * sm.std():.2f}%   residual after m(x)*n(y): "
          f"std {100 * (ndimage.gaussian_filter(resid, 4)).std():.2f}%")

    def save(img, name, k=3.0):
        v = ndimage.gaussian_filter(img, 2) - 1
        lim = k * v.std()
        Image.fromarray((np.clip(v / lim * 0.5 + 0.5, 0, 1) * 255).astype(np.uint8)).save(out / name)

    save(stack, "mask_2d.png")
    save(sep, "mask_separable.png")
    np.savez(out / "mask.npz", col=col, row=row, margin=m, slow=slow, detrend=a.detrend)

    fig, ax = plt.subplots(2, 1, figsize=(14, 7))
    for c in cols:
        ax[0].plot(np.arange(m, SCREEN_W - m), 100 * (c / np.median(c) - 1), lw=0.4, color="0.75")
    ax[0].plot(np.arange(m, SCREEN_W - m), 100 * (col - 1), lw=0.9, color="C0", label="median of all shots")
    ax[0].set_title("m(x): column profile (vertical banding)"); ax[0].set_xlabel("screen x (px)"); ax[0].set_ylabel("%")
    ax[0].legend(); ax[0].grid(alpha=.3)
    ax[1].plot(np.arange(m, SCREEN_H - m), 100 * (row - 1), lw=0.9, color="C1")
    ax[1].set_title("n(y): row profile (horizontal banding)"); ax[1].set_xlabel("screen y (px)"); ax[1].set_ylabel("%")
    ax[1].grid(alpha=.3)
    fig.tight_layout(); fig.savefig(out / "profiles.png", dpi=110)
    print(f"saved to {out.resolve()}")


if __name__ == "__main__":
    main()
