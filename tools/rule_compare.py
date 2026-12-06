#!/usr/bin/env python3
"""Rule Test sahnesinin WE kaydı ile bizim render'ımızı satır satır karşılaştırır.

Kullanım: rule_compare.py <we_kare.png> <bizim_render.(png|jpg)> <çıktı_klasörü>

Rule Test (1920x1080 tuval) satırları, tuval y'si (alttan) ile:
  1000 alphafade, 900 sizechange, 800 colorchange, 700 alphachange,
  600 oscillatealpha, 500 spritetrail, 400 rope
Partiküller x=200'den doğup 200 px/s ile sağa gidiyor (7 s ömür): x - 200 = yaş * 200.

WE pop-out kaydı: 1920 genişlik 1:1, tuvalin üstü ~11 px kırpılmış (Scale Test ölçümü).
Bizim render: 1280x720 (2/3 ölçek).
Her satır için yaş eksenine göre parlaklık (bant içi en büyük), kalınlık (eşik üstü piksel
sayısı) ve renk (R,G,B) profili çıkarılır; CSV ve bir karşılaştırma grafiği yazılır.
"""
import csv
import os
import subprocess
import sys

ROWS = [(1000, "alphafade"), (900, "sizechange"), (800, "colorchange"), (700, "alphachange"),
        (600, "oscillatealpha"), (500, "spritetrail"), (400, "rope")]


def load_rgb(path):
    w, h = map(int, subprocess.check_output(["magick", "identify", "-format", "%w %h", path + "[0]"]).split())
    raw = subprocess.check_output(["magick", path + "[0]", "-alpha", "off", "-depth", "8", "rgb:-"])
    return w, h, raw


def profile(img, canvas_to_px, band):
    w, h, raw = img
    out = []
    for age10 in range(0, 70):            # 0.0 .. 6.9 s
        cx = 200 + age10 * 20             # tuval x
        rows = []
        for cy_top in range(-band, band + 1):
            rows.append(cy_top)
        best = (0, 0, 0)
        thick = 0
        for ox in range(-6, 7):          # noktalar 10 px aralıklı: pencere en az bir noktayı kapsasın
            x, _ = canvas_to_px(cx + ox, 0)
            if not (0 <= x < w):
                continue
            col_thick = 0
            for dy in rows:
                _, y = canvas_to_px(cx + ox, dy)
                if not (0 <= y < h):
                    continue
                i = (y * w + x) * 3
                r, g, b = raw[i], raw[i + 1], raw[i + 2]
                if r + g + b > sum(best):
                    best = (r, g, b)
                if max(r, g, b) > 60:
                    col_thick += 1
            thick = max(thick, col_thick)
        out.append((age10 / 10.0, best, thick))
    return out


def main():
    we_path, our_path, out_dir = sys.argv[1:4]
    os.makedirs(out_dir, exist_ok=True)
    we = load_rgb(we_path)
    our = load_rgb(our_path)
    sw = our[0] / 1920.0
    rows_out = []
    for cy, name in ROWS:
        top = 1080 - cy
        def we_map(x, dy, top=top):
            return int(round(x)), int(round(top + dy - 11))
        def our_map(x, dy, top=top):
            return int(round(x * sw)), int(round((top + dy) * sw))
        pw = profile(we, we_map, 30)
        po = profile(our, lambda x, dy: our_map(x, dy), 30)
        for (age, cw, tw), (_, co, to) in zip(pw, po):
            rows_out.append([name, age, *cw, tw, *co, round(to / sw)])
    path = os.path.join(out_dir, "rule_profiles.csv")
    with open(path, "w", newline="") as f:
        wr = csv.writer(f)
        wr.writerow(["satir", "yas", "we_r", "we_g", "we_b", "we_kalinlik", "biz_r", "biz_g", "biz_b", "biz_kalinlik"])
        wr.writerows(rows_out)
    print("yazıldı:", path)
    # kısa özet: her satırda en büyük parlaklık farkı
    for cy, name in ROWS:
        sel = [r for r in rows_out if r[0] == name]
        diffs = [abs(max(r[2:5]) - max(r[6:9])) for r in sel]
        tdiff = [abs(r[5] - r[9]) for r in sel]
        print(f"{name:15s} en büyük parlaklık farkı {max(diffs):4d}   en büyük kalınlık farkı {max(tdiff):3d}")


if __name__ == "__main__":
    main()
