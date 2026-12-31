#!/usr/bin/env python3
"""PadrosNT duvar kâğıdını çizer: python3 ciz.py -> padros.jpg (numpy ve Pillow gerekir)."""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

W, H = 3840, 2160
here = os.path.dirname(os.path.abspath(__file__))
rgb = lambda h: np.array([int(h[i:i + 2], 16) for i in (1, 3, 5)], float)
y, x = np.mgrid[0:H, 0:W].astype(np.float32)

# Gökyüzü: üstte simgenin moru, ufukta turuncu.
ufuk = 0.70 * H
t = np.clip(y / ufuk, 0, 1)[..., None]
img = np.zeros((H, W, 3))
duraklar = [(0, "#120a1c"), (.45, "#1b1026"), (.72, "#43204a"), (.90, "#a34a45"), (1, "#ff8a3d")]
for (a, c), (b, d) in zip(duraklar, duraklar[1:]):
    k = np.clip((t - a) / (b - a), 0, 1)
    img = np.where(t >= a, rgb(c) * (1 - k) + rgb(d) * k, img)

# Güneş, üst yarısı ufkun üzerinde.
gx, gy, r = W * .5, ufuk - 40, 330
d = np.hypot(x - gx, y - gy)
img += (rgb("#ff8a3d") * .55) * np.exp(-(np.maximum(d - r, 0) / 420) ** 1.2)[..., None]
k = np.clip(r - d, 0, 2)[..., None] / 2
gunes = rgb("#ffd9a8") * (1 - np.clip((y - gy + r) / (2 * r), 0, 1))[..., None] + rgb("#ff9a50") * np.clip((y - gy + r) / (2 * r), 0, 1)[..., None]
img = img * (1 - k) + gunes * k

# Yıldızlar.
rng = np.random.default_rng(7)
yildiz = Image.new("L", (W, H), 0)
cz = ImageDraw.Draw(yildiz)
for _ in range(420):
    sx, sy = rng.uniform(0, W), rng.uniform(0, 1) ** 1.6 * ufuk * .62
    s = rng.uniform(.8, 2.8)
    cz.ellipse((sx - s, sy - s, sx + s, sy + s), fill=int(rng.uniform(60, 220)))
a = np.asarray(yildiz.filter(ImageFilter.GaussianBlur(.8)), float)[..., None] / 255
img = img * (1 - a) + rgb("#ffe9cf") * a

# Tepeler, uzaktan yakına koyulaşır.
xs = np.arange(W) / W
for i, (taban, boy, renk) in enumerate([(.665, .050, "#6d2f4c"), (.725, .060, "#43204a"), (.800, .070, "#2a1638"), (.885, .075, "#150b20")]):
    f = rng.uniform(0, 6.28, 5)
    s = sum(np.sin(xs * 6.28 * n * (1 + .35 * i) + f[j]) / n ** 1.15 for j, n in enumerate((1, 2.3, 4.1, 7.7, 13)))
    ust = (taban - boy * s / 2.2) * H
    k = np.clip(y - ust[None, :], 0, 1.5)[..., None] / 1.5
    sis = np.clip((y - ust[None, :]) / (H * .16), 0, 1)[..., None]
    img = img * (1 - k) + (rgb(renk) * (1.18 - .30 * sis)) * k

img += rng.normal(0, 1.1, (H, W, 1))  # renk basamakları görünmesin
Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).save(os.path.join(here, "padros.jpg"), quality=90, subsampling=0, optimize=True)
