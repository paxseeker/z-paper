# zpaper

Minimal Wayland wallpaper daemon in C11.

Uses `wlr-layer-shell` and `wl_shm` to display static images on each monitor.

## Dependencies

- wayland-client
- wayland-scanner (build)
- pthreads

## Build

```sh
meson setup build
ninja -C build
```

## Usage

```sh
./build/src/zpaper --output eDP-1 --image ~/wallpaper.png --mode cover
```

Or with a config file:

```json
{
  "outputs": [
    { "name": "eDP-1", "image": "/home/user/wallpaper.png", "mode": "cover" }
  ]
}
```

```sh
./build/src/zpaper --config ~/.config/zpaper/config.json
```

Running the CLI (e.g. `--output ... --image ...`) while a daemon is already
running will update the config file and signal the running daemon to reload,
then exit — only one daemon stays alive.

### Fit modes

| Mode | Behavior |
|------|----------|
| `cover` | Crop to fill (like CSS cover) |
| `fill` | Stretch to fill |
| `fit` | Fit within, letterbox |
| `center` | Original size, centered |
| `tile` | Original size, tiled |

### Signals

- `SIGUSR1` — reload wallpapers (also reloads on file change via inotify)

## NixOS

```nix
{
  imports = [ inputs.zpaper.nixosModules.zpaper ];

  services.zpaper = {
    enable = true;
    outputs = [
      { name = "eDP-1"; image = "/home/user/wallpaper.png"; mode = "cover"; }
    ];
  };
}
```

## License

MIT
