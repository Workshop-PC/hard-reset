"""Measure horizontal shift between the two eye images of an OpenXR Simulator preview grab (side by side).
A copied (mono) picture gives the SAME shift everywhere; true stereo gives a larger shift for near things than far.
    python eye_disparity.py preview.png [top_skip_px]
Prints the best shift (pixels, right-eye minus left-eye) for horizontal bands: far (upper middle) and near (bottom)."""
import sys
import numpy as np
from PIL import Image

MAX_SHIFT_FRAC = 0.45   # search shifts up to this fraction of one eye's width
BANDS = {"far (35-50% height)": (0.35, 0.50), "middle (50-65%)": (0.50, 0.65), "near (80-95%, gun/hand)": (0.80, 0.95)}

im = np.asarray(Image.open(sys.argv[1]).convert("L"), dtype=np.float32)
top = int(sys.argv[2]) if len(sys.argv) > 2 else 0
im = im[top:]
h, w = im.shape
half = w // 2
L, R = im[:, :half], im[:, half:half * 2]
maxs = int(half * MAX_SHIFT_FRAC)
for name, (a, b) in BANDS.items():
    l = L[int(h * a):int(h * b)]; r = R[int(h * a):int(h * b)]
    l = l - l.mean(); r = r - r.mean()
    best, bs = -1e30, 0
    for s in range(-maxs, maxs + 1):
        if s >= 0: x, y = l[:, s:], r[:, :half - s]
        else:      x, y = l[:, :half + s], r[:, -s:]
        c = float((x * y).sum() / (np.sqrt((x * x).sum() * (y * y).sum()) + 1e-6))
        if c > best: best, bs = c, s
    print(f"{name:28s} shift {bs:+5d} px  ({bs / half * 100:+.1f}% of eye width)  match {best:.2f}")
