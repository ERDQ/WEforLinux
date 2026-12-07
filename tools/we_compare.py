#!/usr/bin/env python3
"""Orijinal Wallpaper Engine (Wine) ile bizim çizimi toplu karşılaştırır.

Her sahne için: WE'ye `-control openWallpaper -playInWindow` gönderilir, "Wallpaper Pop-out"
penceresinden kareler alınır (pencerenin masaüstüne kısa süre geçilip geri dönülür), aynı
boyutta `--render-test` ile bizim kare çizilir ve yan yana bir görsel + kaba bir fark skoru
(RMSE) üretilir. Sonuç: <out>/index.tsv (en farklıdan en aza), <out>/cmp/<id>.png.

Kullanım: we_compare.py <çıktı-klasörü> [id1,id2,...] [--frames N] [--load-wait SN] [--workspace N] [--output AD]
  --workspace N: tüm işi N. masaüstünde yap (oraya geçilir, pop-out oraya taşınır, geri dönülmez)
  --hidden:      (önerilen) WE pencereleri gizli özel çalışma alanında (special:wecap) açılır ve tek pencere
                 olarak yakalanır (grim -T, tools/toplevels); bizim çizim pencerelerin arkasında (layer-shell
                 BOTTOM) alınır. Kullanıcının masaüstü/ekranı değişmez. Kural kurulumu araç tarafından yapılır.
  --output AD:   kullanıcının ekranına hiç dokunmadan, sanal monitörde (ör. HEADLESS-1) çalış. Önceden:
                 hyprctl output create headless, uzağa konumla, ve "Wallpaper Pop-out" penceresini o
                 monitöre yollayan bir pencere kuralı (no_initial_focus) ekle. Masaüstü değiştirilmez.
WE çalışıyor olmalı (Steam'den başlatılmış, sistem Wine, ~/.wine prefix'i).
"""
import json, os, subprocess, sys, time

HOME = os.path.expanduser("~")
WE_EXE = HOME + "/.local/share/Steam/steamapps/common/wallpaper_engine/wallpaper64.exe"
WORKSHOP = HOME + "/.steam/steamapps/workshop/content/431960"
STUDIO = os.environ.get("WE_STUDIO", HOME + "/wallpaper-engine/build/wallpaper-engine-studio")
POP = "Wallpaper Pop-out"


def sh(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, **kw)


def hypr(cmd):
    return json.loads(sh(["hyprctl", cmd, "-j"]).stdout)


def focus(ws):
    sh(["hyprctl", "dispatch", "hl.dsp.focus({ workspace = %s })" % ws])


def pop_window():
    for c in hypr("clients"):
        if c["title"] == POP:
            return c
    return None


def active_ws():
    return hypr("activeworkspace")["id"]


def scenes():
    out = []
    for d in sorted(os.listdir(WORKSHOP)):
        p = os.path.join(WORKSHOP, d)
        pj = os.path.join(p, "project.json")
        if not os.path.isfile(pj):
            continue
        try:
            j = json.load(open(pj, encoding="utf-8-sig"))
        except Exception:
            continue
        if str(j.get("type", "")).lower() != "scene":
            continue
        if not (os.path.exists(os.path.join(p, "scene.pkg")) or os.path.exists(os.path.join(p, "scene.json"))):
            continue
        out.append((d, j.get("title", d)))
    return out


def we_main_pid():
    """Ana WE sürecinin pid'i (komut satırında -control OLMAYAN wallpaper64.exe), yoksa None."""
    for pid in os.listdir("/proc"):
        if not pid.isdigit():
            continue
        try:
            cmd = open(f"/proc/{pid}/cmdline", "rb").read().split(b"\0")
        except OSError:
            continue
        if cmd and cmd[0].endswith(b"wallpaper64.exe") and b"-control" not in cmd:
            return pid
    return None


def we_running():
    return we_main_pid() is not None


def we_crash_dialog():
    """WE çökünce süreç ayakta kalıp "Error" başlıklı bir pencere açıyor (Wallpaper Engine has crashed)."""
    return any(c["title"] == "Error" and c["class"] in ("steam_app_431960", "wallpaper64.exe") for c in hypr("clients"))


def stop_we():
    """Çökmüş WE'yi kapat (çökme penceresi açıkken WE kendiliğinden kapanmıyor)."""
    sh(["pkill", "-TERM", "-f", "wallpaperui.exe"])
    sh(["pkill", "-TERM", "-f", "wallpaper64.exe"])
    for _ in range(20):
        time.sleep(0.5)
        if not we_running():
            return


def wine_cmd():
    """WE'nin çalıştığı ortama göre wine komutu ve ortam değişkenleri. Steam'den başlatılan WE
    Proton (compatdata/431960/pfx) içinde, elle başlatılan sistem Wine'ı (~/.wine) ile çalışabiliyor;
    -control komutu ancak aynı prefix'teki wineserver'a giderse WE'ye ulaşıyor."""
    pid = we_main_pid()
    exe = os.readlink(f"/proc/{pid}/exe") if pid else ""
    env = dict(os.environ)
    if "/files/lib/wine/" in exe:   # Proton: .../Proton X/files/lib/wine/...
        root = exe.split("/files/lib/wine/")[0]
        env["WINEPREFIX"] = HOME + "/.local/share/Steam/steamapps/compatdata/431960/pfx"
        return [root + "/files/bin/wine"], env
    return ["wine"], env


def kill_control():
    sh(["pkill", "-f", "wallpaper64.exe -control"])


def ensure_we(log):
    """WE kapalıysa (çöktüyse) Steam üzerinden yeniden başlat."""
    if we_running():
        return True
    log("  WE kapalı: Steam ile yeniden başlatılıyor")
    kill_control()
    # Bellek sınırıyla: WE arayüzü + motor sistemi OOM'a sokmuştu
    subprocess.Popen(["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=2G", "-p", "MemorySwapMax=0",
                      "steam", "-silent", "-applaunch", "431960"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(90):
        time.sleep(1)
        if we_running():
            time.sleep(12)   # arayüz ve motor hazır olsun
            # Çöküşten sonra WE "Safe Start" diye soruyor: varsayılan düğme (OK) için Enter
            ui = next((c for c in hypr("clients") if c["title"] == "Wallpaper UI"), None)
            if ui:
                sh(["hyprctl", "dispatch", 'hl.dsp.send_shortcut({ mods = "", key = "Return", window = "address:%s" })' % ui["address"]])
                time.sleep(2)
            return True
    log("  WE yeniden başlatılamadı")
    return False


def open_in_we(wid, w, h):
    pj = os.path.realpath(os.path.join(WORKSHOP, wid, "project.json"))
    winpath = "Z:" + pj.replace("/", "\\")
    wine, env = wine_cmd()
    p = subprocess.Popen(wine + [WE_EXE, "-control", "openWallpaper", "-file", winpath,
                          "-playInWindow", POP, "-width", str(w), "-height", str(h)],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
    try:
        p.wait(timeout=30)
    except subprocess.TimeoutExpired:
        p.kill()
        kill_control()
        raise


def capture_we_output(outdir, n, interval, output):
    """Sanal monitördeki pop-out'tan, masaüstü değiştirmeden n kare al."""
    win = pop_window()
    if not win:
        return 0, None
    mon = next((m for m in hypr("monitors") if m["name"] == output), None)
    if mon is None:
        return 0, None
    # WE pop-out'u kendi seçtiği konumda açabiliyor (ör. iki monitör arasındaki boşluk): monitörün köşesine
    if win["at"] != [mon["x"], mon["y"]]:
        sh(["hyprctl", "dispatch", 'hl.dsp.window.move({ x = %d, y = %d, window = "address:%s" })'
            % (mon["x"], mon["y"], win["address"])])
        time.sleep(0.5)
        win = pop_window() or win
    got = 0
    for i in range(n):
        win = pop_window()
        if not win:
            break
        x, y = win["at"]
        ww, hh = win["size"]
        if sh(["grim", "-g", f"{x},{y} {ww}x{hh}", f"{outdir}/we_{i:03d}.png"]).returncode == 0:
            got += 1
        time.sleep(interval)
    return got, (win["size"] if win else None)


TOPLEVELS = HOME + "/wallpaper-engine/tools/toplevels/toplevels"


def hidden_rules():
    """WE pencerelerini görünmeyen özel çalışma alanına sessizce yollayan kurallar (odak çalmaz)."""
    for name, key, val in (("wecap-pop", "title", "Wallpaper Pop-out"), ("wecap-app", "class", "steam_app_431960"),
                           ("wecap-exe", "class", "wallpaper64.exe"), ("wecap-ui", "class", "wallpaperui.exe")):
        sh(["hyprctl", "eval", 'hl.window_rule({ name = "%s", match = { %s = "%s" }, workspace = "special:wecap silent", '
            'no_initial_focus = true, render_unfocused = true, focus_on_activate = false })' % (name, key, val)])


def capture_we_hidden(outdir, n, interval):
    """Pop-out'u ekranda göstermeden (ext-foreign-toplevel kimliğiyle grim -T) n kare al."""
    # Kural öncesi açılmış ya da sınıfı sonradan değişen WE pencereleri (kenarlık/gölge) kullanıcının
    # masaüstünde kalmasın: odak değiştirmeden gizli alana taşı
    for c in hypr("clients"):
        if c["class"] in ("steam_app_431960", "wallpaper64.exe", "wallpaperui.exe") and not c["workspace"]["name"].startswith("special"):
            sh(["hyprctl", "dispatch", 'hl.dsp.window.move({ workspace = "special:wecap", window = "address:%s", follow = false })' % c["address"]])
    if not os.path.exists(TOPLEVELS):
        sh([os.path.dirname(TOPLEVELS) + "/build.sh"])
    ident = None
    for line in sh([TOPLEVELS]).stdout.splitlines():
        parts = line.split("\t")
        if len(parts) >= 3 and parts[2] == POP:
            ident = parts[0]
    if not ident:
        return 0, None
    got = 0
    for i in range(n):
        f = f"{outdir}/we_{i:03d}.png"
        if sh(["grim", "-T", ident, f]).returncode == 0:
            got += 1
        time.sleep(interval)
    size = None
    if got:
        r = sh(["magick", "identify", "-format", "%w %h", f"{outdir}/we_000.png"]).stdout.split()
        size = [int(r[0]), int(r[1])] if len(r) == 2 else None
    return got, size


def capture_we(outdir, n, interval, workspace=None):
    """Pop-out'un masaüstüne geç, n kare al, eski masaüstüne dön. Başarılı kare sayısını döndürür.
    workspace verilirse: her şey o masaüstünde yapılır (pencere oraya taşınır, geri dönülmez)."""
    win = pop_window()
    if not win:
        return 0, None
    if workspace is not None:
        if active_ws() != workspace:
            focus(workspace)
            time.sleep(0.5)
        if win["workspace"]["id"] != workspace:
            sh(["hyprctl", "dispatch", 'hl.dsp.window.move({ workspace = "%d", window = "address:%s" })' % (workspace, win["address"])])
            time.sleep(0.8)
    prev = active_ws()
    win = pop_window() or win
    ws = win["workspace"]["id"]
    if ws != prev:
        focus(ws)
        time.sleep(1.0)
    got = 0
    try:
        for i in range(n):
            win = pop_window()
            if not win or win["workspace"]["id"] != active_ws():
                break
            x, y = win["at"]
            ww, hh = win["size"]
            if sh(["grim", "-g", f"{x},{y} {ww}x{hh}", f"{outdir}/we_{i:03d}.png"]).returncode == 0:
                got += 1
            time.sleep(interval)
    finally:
        if ws != prev:
            focus(prev)
    return got, (win["size"] if win else None)


def render_ours(wid, outdir, w, h, frames, output=None):
    env = dict(os.environ)
    if output:
        env["WE_RENDER_TEST_SCREEN"] = output   # test yüzeyi de sanal monitörde açılsın
    sh([STUDIO, "--render-test", "--out", outdir, "--ids", wid, "--width", str(w), "--height", str(h),
        "--frames", str(frames), "--interval", "500"], timeout=180, env=env)
    img = os.path.join(outdir, "img")
    return sorted(os.path.join(img, f) for f in os.listdir(img) if f.endswith(".png")) if os.path.isdir(img) else []


def rmse(a, b):
    r = sh(["magick", "compare", "-metric", "RMSE", a, b, "null:"])
    try:
        return float(r.stderr.split("(")[1].split(")")[0])
    except Exception:
        return -1.0


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    out = args[0]
    ids = None
    frames, load_wait, workspace, output, hidden = 4, 7.0, None, None, False
    i = 1
    while i < len(args):
        if args[i] == "--frames":
            frames = int(args[i + 1]); i += 2
        elif args[i] == "--workspace":
            workspace = int(args[i + 1]); i += 2
        elif args[i] == "--hidden":
            hidden = True; i += 1
        elif args[i] == "--output":
            output = args[i + 1]; i += 2
        elif args[i] == "--load-wait":
            load_wait = float(args[i + 1]); i += 2
        else:
            ids = set(args[i].split(",")); i += 1
    os.makedirs(out + "/cmp", exist_ok=True)
    if hidden:
        hidden_rules()
    # WE'yi pencere modunda çökertenler (bilinen): atlanır, gereksiz yeniden başlatma olmasın
    skip = {"2918570218", "3346272138", "2905242840", "2782949537"}
    todo = [s for s in scenes() if (ids is None and s[0] not in skip) or (ids is not None and s[0] in ids)]
    if workspace is not None:
        focus(workspace)   # WE pop-out'u ve bizim test penceremiz bu masaüstünde açılır
        time.sleep(0.5)
    rows = []
    log = lambda m: print(m, flush=True)

    def done(wid, title, score, status):
        rows.append((wid, title, score, status))
        json.dump({"id": wid, "title": title, "score": score, "status": status},
                  open(os.path.join(out, wid, "result.json"), "w"))

    for k, (wid, title) in enumerate(todo, 1):
        wd = os.path.join(out, wid)
        prev = os.path.join(wd, "result.json")
        if os.path.exists(prev):   # önceki çalıştırmada bitti: kaldığı yerden devam
            r = json.load(open(prev))
            rows.append((r["id"], r["title"], r["score"], r["status"]))
            continue
        log(f"[{k}/{len(todo)}] {wid} {title}")
        os.makedirs(wd + "/we", exist_ok=True)
        if not ensure_we(log):
            break
        try:
            open_in_we(wid, 1920, 1080)
        except subprocess.TimeoutExpired:
            log("  WE komutu zaman aşımı")
        time.sleep(load_wait)
        if not we_running() or we_crash_dialog():
            log("  WE bu wallpaper'da çöktü")
            done(wid, title, -1.0, "we-coktu")
            if we_running():
                stop_we()   # ensure_we bir sonraki sahnede yeniden başlatır
            continue
        got, size = (capture_we_hidden(wd + "/we", frames, 0.5) if hidden
                     else capture_we_output(wd + "/we", frames, 0.5, output) if output
                     else capture_we(wd + "/we", frames, 0.5, workspace))
        if got == 0:
            log("  WE karesi alınamadı (pencere yok/gizli)")
            done(wid, title, -1.0, "we-yok")
            continue
        w, h = size
        ours = render_ours(wid, wd + "/ours", w, h, frames, output)
        if not ours:
            done(wid, title, -1.0, "bizim-yok")
            continue
        we0 = f"{wd}/we/we_{min(1, got - 1):03d}.png"
        our0 = ours[min(1, len(ours) - 1)]
        score = rmse(we0, our0)
        sh(["magick", "montage", we0, our0, "-tile", "2x1", "-geometry", "960x540+4+4",
            "-background", "gray25", "-title", f"{wid} {title}  (sol WE, sag biz)  RMSE {score:.3f}",
            f"{out}/cmp/{wid}.png"])
        done(wid, title, score, "ok")
        log(f"  RMSE {score:.3f}")
    rows.sort(key=lambda r: -r[2])
    with open(out + "/index.tsv", "w") as f:
        for r in rows:
            f.write("\t".join([r[0], r[1], f"{r[2]:.4f}", r[3]]) + "\n")
    print("bitti:", out + "/index.tsv", flush=True)


if __name__ == "__main__":
    main()
