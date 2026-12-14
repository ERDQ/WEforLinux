# WEforLinux

[English](README.md)

[Wallpaper Engine](https://store.steampowered.com/app/431960/) duvar kağıtlarını Wayland'da yerel olarak çalıştırır. C++ ve Qt 6 ile yazıldı; `layer-shell` ile arka plan katmanına çizer.

> **Resmi olmayan proje.** Wallpaper Engine, geliştiricisi veya Valve ile bağlantısı yoktur. Wallpaper Engine dosyaları ya da Atölye içeriği içermez. Steam'de kendi Wallpaper Engine kopyanız olmalıdır.

> **Geliştirme sürüyor.** Birçok duvar kağıdı orijinalden farklı görünür, bazıları çalışmaz. Arch Linux, Hyprland ve Qt 6.12 üzerinde geliştirilip denendi.

## Özellikler

- Scene duvar kağıtları: katmanlar, efektler (WE shader'ları çalışma anında çevrilip derlenir), partiküller, puppet warp, 3B modeller, SceneScript
- Video ve web duvar kağıtları
- Sese tepki veren duvar kağıtları
- Monitör başına duvar kağıdı ve fare girdisini duvar kağıdına gönderen etkileşimli mod
- Kütüphane ekranı, Steam Atölyesi arama ve indirme (`steamcmd` ile)
- Performans kuralları: tam ekran, ekranı kaplamış ya da odaktaki pencere varken veya ekran kapalıyken sürdür, sustur ya da duraklat; FPS sınırı
- Türkçe ve İngilizce arayüz

## Gereksinimler

- `wlr-layer-shell` destekleyen bir Wayland bileşitleyici (Hyprland, Sway ve diğer wlroots tabanlılar, KDE Plasma). GNOME desteklenmez.
- Pencereye bağlı performans kuralları Hyprland ister. FPS sınırı her yerde çalışır.
- Qt 6 (özel başlıklarıyla Base, Declarative, Quick3D, Multimedia, WebEngine, ShaderTools), LayerShellQt, zlib, CMake 3.16+, C++17 derleyicisi
- Steam'den kurulu Wallpaper Engine (ortak dosyaları kurulum klasöründen okunur)
- İsteğe bağlı: `pw-record` veya `parec` (ses tepkisi), `playerctl` (medya bilgisi), `steamcmd` (Atölyeden indirme)

## Kurulum

```bash
git clone https://github.com/ERDQ/WEforLinux.git
cd WEforLinux
./install.sh
```

Betik bağımlılıkları kurar, derler ve `~/.local` altına yükler. Arch Linux'ta denendi; Fedora ve Debian/Ubuntu paket listeleri denenmedi.

| Seçenek | Etkisi |
|---|---|
| `--prefix DIR` | Başka bir klasöre kurar |
| `--no-deps` | Sistem paketlerini atlar |
| `--autostart` | Oturum açılışında arka planda başlatır (XDG autostart) |
| `--debug` | Debug derleme |
| `--uninstall` | Kurulan dosyaları siler (aynı `--prefix` ile) |

`uwsm` kullanmayan Hyprland'da `--autostart` yerine ayar dosyanıza şunu ekleyin:

```
exec-once = ~/.local/bin/wallpaper-engine-studio --daemon
```

### Elle derleme

```bash
cmake -B build
cmake --build build -j"$(nproc)"
./build/wallpaper-engine-studio
```

Varsayılan derleme `-march=native` kullanır. Program başka bir makinede çalışacaksa `-DWE_NATIVE=OFF` ekleyin.

## Kullanım

```bash
wallpaper-engine-studio            # kütüphane penceresini açar
wallpaper-engine-studio --daemon   # yalnız duvar kağıtları, pencere gizli
```

Çalışan uygulamayı yönetme (ör. bir kısayoldan):

```bash
echo toggle > ~/.cache/wallpaper-engine-studio.ctl   # show | hide | toggle | quit
```

## Güvenlik notları

Web duvar kağıtları, Atölyeden gelen üçüncü taraf HTML ve JavaScript kodudur. Şu anda:

- QtWebEngine korumalı alanı (sandbox) **kapalıdır** ve
- web duvar kağıtlarının **yerel dosyaları okumasına izin verilir** (`file://`).

Kötü niyetli bir web duvar kağıdı, kullanıcınızın okuyabildiği dosyaları okuyabilir. Yalnız güvendiğiniz web duvar kağıtlarını çalıştırın.

## Geliştirme

| Araç | Amaç |
|---|---|
| `wallpaper-engine-studio --render-test --out DIR --ids ID` | Duvar kağıtlarını görüntüye çizip rapor üretir |
| `shader_batch` | Shader'ları toplu çevirip derler |
| `tools/` | Çıktıyı orijinal Wallpaper Engine ile karşılaştıran betikler |

`WE_QML_PATH=/yol/main.qml` hangi QML dosyalarının yükleneceğini değiştirir.

## Teşekkürler

- Almamu'nun [linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine) projesi: doku biçimi ve çizim davranışı için referans
- [RePKG](https://github.com/notscuffed/repkg): paket ve doku düzeni için referans

## Lisans

[MIT](LICENSE). Wallpaper Engine ve Atölye içeriği kendi sahiplerine aittir.
