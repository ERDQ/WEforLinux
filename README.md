# WEforLinux

[Türkçe](README.tr.md)

Run [Wallpaper Engine](https://store.steampowered.com/app/431960/) wallpapers natively on Wayland. Written in C++ and Qt 6, drawn on the background layer with `layer-shell`.

> **Unofficial project.** Not affiliated with or endorsed by Wallpaper Engine, its developer or Valve. No Wallpaper Engine assets or Workshop content are included. You need your own copy of Wallpaper Engine on Steam.

> **Work in progress.** Many wallpapers differ from the original and some do not work. Developed and tested on Arch Linux with Hyprland and Qt 6.12.

## Features

- Scene wallpapers: layers, effects (WE shaders are translated and compiled at runtime), particles, puppet warp, 3D models, SceneScript
- Video and web wallpapers
- Audio-reactive wallpapers
- Per-monitor wallpapers and an interactive mode that sends mouse input to the wallpaper
- Library browser and Steam Workshop search and download (through `steamcmd`)
- Performance rules: keep running, mute or pause when a window is fullscreen, maximized or focused, or the display is off; FPS limit
- Interface in English and Turkish

## Requirements

- A Wayland compositor with `wlr-layer-shell` (Hyprland, Sway and other wlroots compositors, KDE Plasma). GNOME is not supported.
- Window-based performance rules need Hyprland. The FPS limit works everywhere.
- Qt 6 (Base with private headers, Declarative, Quick3D, Multimedia, WebEngine, ShaderTools), LayerShellQt, zlib, CMake 3.16+, a C++17 compiler
- Wallpaper Engine installed through Steam (its shared assets are read from the install folder)
- Optional: `pw-record` or `parec` (audio reaction), `playerctl` (media info), `steamcmd` (Workshop downloads)

## Install

```bash
git clone https://github.com/ERDQ/WEforLinux.git
cd WEforLinux
./install.sh
```

The script installs the dependencies, builds, and installs into `~/.local`. It is tested on Arch Linux; the Fedora and Debian/Ubuntu package lists are untested.

| Option | Effect |
|---|---|
| `--prefix DIR` | Install somewhere else |
| `--no-deps` | Skip system packages |
| `--autostart` | Start in the background at login (XDG autostart) |
| `--debug` | Debug build |
| `--uninstall` | Remove installed files (pass the same `--prefix`) |

On Hyprland without `uwsm`, add this to your config instead of `--autostart`:

```
exec-once = ~/.local/bin/wallpaper-engine-studio --daemon
```

### Manual build

```bash
cmake -B build
cmake --build build -j"$(nproc)"
./build/wallpaper-engine-studio
```

The default build uses `-march=native`. Add `-DWE_NATIVE=OFF` if the binary will run on another machine.

## Usage

```bash
wallpaper-engine-studio            # open the library window
wallpaper-engine-studio --daemon   # wallpapers only, window hidden
```

Control a running instance, for example from a keybinding:

```bash
echo toggle > ~/.cache/wallpaper-engine-studio.ctl   # show | hide | toggle | quit
```

## Security notes

Web wallpapers are third-party HTML and JavaScript from the Workshop. Currently:

- the QtWebEngine sandbox is **disabled**, and
- web wallpapers are **allowed to read local files** (`file://`).

A malicious web wallpaper could read files that your user can read. Only run web wallpapers you trust.

## Development

| Tool | Purpose |
|---|---|
| `wallpaper-engine-studio --render-test --out DIR --ids ID` | Render wallpapers to images with a report |
| `shader_batch` | Translate and compile shaders in bulk |
| `tools/` | Scripts that compare output with the original Wallpaper Engine |

`WE_QML_PATH=/path/to/main.qml` overrides which QML files are loaded. Source comments are mostly in Turkish.

## Credits

- [linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine) by Almamu: reference for the texture format and rendering behaviour
- [RePKG](https://github.com/notscuffed/repkg): reference for the package and texture layout

## License

[MIT](LICENSE). Wallpaper Engine and Workshop content belong to their respective owners.
