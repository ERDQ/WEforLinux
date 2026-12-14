#!/usr/bin/env bash
# Orijinal Wallpaper Engine (Proton) penceresini kaydeder: belirli aralıklarla kareler alır, böylece
# animasyonlar da karşılaştırılabilir. Pencere ekranda görünür olmalı (grim ekranda olanı yakalar).
# Kullanım: we_capture.sh <çıktı-klasörü> [kare-sayısı=12] [aralık-sn=0.5] [başlık-filtresi]
out=${1:?çıktı klasörü}; n=${2:-12}; iv=${3:-0.5}; filt=${4:-}
mkdir -p "$out"
python3 - "$filt" "$out" "$n" "$iv" <<'PY'
import json, subprocess, sys, time
filt, out, n, iv = sys.argv[1].lower(), sys.argv[2], int(sys.argv[3]), float(sys.argv[4])

def find():
    cl = json.loads(subprocess.check_output(['hyprctl', 'clients', '-j']))
    mons = json.loads(subprocess.check_output(['hyprctl', 'monitors', '-j']))
    active = {m['activeWorkspace']['id'] for m in mons}
    c = [w for w in cl if (w['class'].lower().startswith('wallpaper') or w['class'] == 'steam_app_431960')
         and w['class'] != 'wallpaper-engine-studio'
         and w['size'][0] > 100 and w['size'][1] > 100 and filt in w['title'].lower()]
    c.sort(key=lambda w: w['size'][0] * w['size'][1], reverse=True)
    return c, active

cands, active = find()
if not cands:
    sys.exit('WE penceresi bulunamadı')
for w in cands:
    print('aday:', w['class'], '|', w['title'], '|', w['at'], w['size'], 'ws', w['workspace']['id'],
          'görünür' if w['workspace']['id'] in active else 'GİZLİ')
for i in range(n):
    cands, active = find()
    vis = [w for w in cands if w['workspace']['id'] in active]
    if not vis:
        sys.exit('pencere etkin çalışma alanında değil')
    w = vis[0]
    x, y = w['at']; ww, hh = w['size']
    subprocess.check_call(['grim', '-g', f'{x},{y} {ww}x{hh}', f'{out}/we_{i:03d}.png'])
    time.sleep(iv)
print('kaydedildi:', out, n, 'kare')
PY
