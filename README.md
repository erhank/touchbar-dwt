# touchbar-dwt

Lightweight, event-driven **Disable-While-Typing (DWT)** sidecar daemon for MacBook Pro Touch Bars on Linux (e.g., Intel T2 and Apple Silicon Macs running [`tiny-dfr`](https://github.com/AsahiLinux/tiny-dfr)).

## Why

The MacBook Pro Touch Bar is notoriously easy to brush accidentally while typing — especially when reaching for the number row or `Backspace`. On Linux:

- `libinput`'s built-in Disable-While-Typing only applies to touchpads, whereas the Touch Bar digitizer is exposed as a touchscreen (`ID_INPUT_TOUCHSCREEN=1`).
- The T2 Touch Bar digitizer does not report touch pressure, contact area, or meaningful Y-axis variation (it reports a constant midpoint Y), so palm-size and vertical-deadzone filtering aren't available.

`touchbar-dwt` solves this cleanly as a zero-dependency C sidecar alongside `tiny-dfr`, with no fork or patches required.

## How it works

- Watches key presses and key repeats on the internal keyboard via Linux `evdev`.
- Inhibits the Touch Bar input device via `/sys/class/input/input*/inhibited` while you are typing, then re-enables it after a configurable cooldown (`--timeout-ms`).
- **Excludes modifiers and `Fn`** (`Ctrl`, `Shift`, `Alt`, `Super`, `Fn`) so keyboard shortcuts and `Fn` layer switching stay immediate.
- **Zero-polling / battery friendly:** blocks indefinitely in `poll(..., -1)` when idle (**0 wakeups/sec**, 0% CPU), writes to sysfs only twice per typing burst (`1` on first keypress, `0` after cooldown), and lets the CPU remain in deep C-states.
- **Resilient:** dynamically discovers devices by name (survives `event*`/`input*` renumbering and suspend/resume) and always re-enables the Touch Bar (`inhibited=0`) on exit.

## Build & Test

Requires only a C compiler (`gcc`/`clang`) and Linux headers.

```bash
make
```

Test in the foreground with verbose logging to dial in your preferred cooldown (`Ctrl+C` cleanly re-enables the Touch Bar):

```bash
sudo ./touchbar-dwt --timeout-ms 1000 --verbose
```

## Install (systemd)

```bash
sudo make install
sudo systemctl daemon-reload
sudo systemctl enable --now touchbar-dwt.service
```

Check status:

```bash
systemctl status touchbar-dwt.service
```

## Configuration

Edit `--timeout-ms` in `/etc/systemd/system/touchbar-dwt.service` (default in the unit file is `1000` ms; `300`–`500` ms is snappier, `1000` ms is more conservative), then reload:

```bash
sudo systemctl daemon-reload
sudo systemctl restart touchbar-dwt.service
```

### CLI Options

```
--timeout-ms N     Cooldown after last keypress in ms (default: 300, range: 50-5000)
--keyboard NAME    Internal keyboard input device name
--touchbar NAME    Touch Bar input device name
--verbose          Log inhibit state transitions to stderr
-h, --help         Show help
```

By default it matches:
- Keyboard: `Apple Inc. Apple Internal Keyboard / Trackpad`
- Touch Bar: `Apple Inc. Touch Bar Display Touchpad`, `MacBookPro17,1 Touch Bar`, or `Mac14,7 Touch Bar`

## Uninstall

```bash
sudo systemctl disable --now touchbar-dwt.service
sudo make uninstall
sudo systemctl daemon-reload
```

## License

[MIT](LICENSE)
