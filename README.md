# PC Power Monitor

**English** | [Türkçe](README.tr.md)

PC Power Monitor is a native **C++20** Linux desktop app that measures your PC's power consumption and keeps real-time and historical statistics in the GNOME top bar. Click the lightning icon in the top bar to open a GTK4 dashboard with a live component breakdown, daily/weekly/monthly energy totals, costs, and charts.

> The desktop interface is currently in Turkish. Documentation is available in English and Turkish.
>
> Developed and tested on Ubuntu 24.04 with GNOME 46 (X11), an Intel Core i9-12900KS and an NVIDIA GeForce RTX 4090. Other distributions and desktop environments may need small adjustments.

## Screenshot

![PC Power Monitor dashboard](docs/screenshots/dashboard.png)

*Dashboard: live power, component breakdown, daily/weekly/monthly totals, and 24-hour / 14-day charts.*

## Features

- Live total power draw and component breakdown in the top bar (`⚡ 180 W`)
- GTK4 + libadwaita dashboard: live power, per-component details, daily/weekly/monthly kWh, cost, 24-hour and 14-day charts
- **Measured** CPU power via Intel RAPL and **measured** GPU power via NVIDIA NVML
- **Estimated** RAM, NVMe, and motherboard/fan power, clearly labelled in the UI
- Configurable electricity tariff (TRY/kWh) and estimate coefficients
- Local SQLite history (1-second sampling, 400-day retention), no telemetry, no network access
- Systemd integration: root RAPL helper at boot, per-user daemon/tray service at graphical login
- Installable Debian package (`.deb`) with automatic migration from the legacy user-level install
- Standalone native binary: GTK4, Cairo charts, direct GDBus StatusNotifierItem + DBusMenu, `dlopen` NVML

## Power sources

| Component | Source | Label |
|---|---|---|
| CPU | Intel RAPL package power (`package-0`, fresh within 3 s) | Measured |
| CPU (fallback) | `idle + (PL1 − idle) × (utilization/100)^1.15` | Estimated |
| GPU | NVIDIA NVML `power.draw` (GPU 0) | Measured |
| RAM | DIMMs × (2.2 W + 3.0 W × memory utilization) | Estimated |
| NVMe | Per drive: 1.5 W + 3.5 W × min(1, MB/s ÷ 1000) | Estimated |
| Motherboard + fans | 14 W + 6 W + 10% of CPU power (VRM loss) | Estimated |

The total is the sum of these components. PSU efficiency loss, monitors, USB peripherals, and wall-socket draw are **not** included. RAM, NVMe, and motherboard/fan power are model estimates because most consumer hardware exposes no standard Linux power telemetry for them; the UI labels every value as *Measured* or *Estimated*. Default coefficients live in `config.json` under `estimates`.

## Requirements

- Linux x86_64 with systemd
- GNOME Shell with `ubuntu-appindicators` (or another StatusNotifierItem host) for the top-bar icon
- GTK4, libadwaita, Cairo, GLib/GIO, SQLite3, JSON-GLib
- NVIDIA driver for GPU power measurement (`libnvidia-ml.so.1`); CPU RAPL access is provided by the included root helper
- Build tools: `g++` (C++20), `cmake`, `pkg-config`, and the development packages below

```bash
sudo apt install g++ cmake pkg-config dpkg libgtk-4-dev libadwaita-1-dev \
     libglib2.0-dev libcairo2-dev libsqlite3-dev libjson-glib-dev
```

## Build

```bash
git clone https://github.com/kdqemre/pc-power-monitor.git
cd pc-power-monitor
./scripts/build.sh
./build/pc-power-tests
```

Products:

- `build/pc-power` — daemon, dashboard, CLI
- `build/pc-power-rapl-helper` — root RAPL reader
- `build/pc-power-tests` — C++ unit tests

If development packages are missing, `scripts/build.sh` prints the required `apt install` command.

## Install

### Debian/Ubuntu package (recommended)

Download the prebuilt package from [GitHub Releases](https://github.com/kdqemre/pc-power-monitor/releases/tag/v2.0.0-4):

```bash
curl -LO https://github.com/kdqemre/pc-power-monitor/releases/download/v2.0.0-4/pc-power-monitor_2.0.0-4_amd64.deb
sudo apt install ./pc-power-monitor_2.0.0-4_amd64.deb
systemctl --user daemon-reload
pc-power start
```

Or build the package from source:

```bash
./scripts/build-deb.sh
sudo apt install ./dist/pc-power-monitor_2.0.0-4_amd64.deb
systemctl --user daemon-reload
pc-power start
```

`sudo` asks for your own Linux account password; nothing is shown while you type it.

After installation:

- **At boot:** `pc-power-rapl.service` starts automatically as a system service.
- **At graphical login:** `pc-power-monitor.service` starts automatically via the global user unit (`/etc/systemd/user/graphical-session.target.wants/`) and the `/etc/xdg/autostart/pc-power-monitor.desktop` fallback.
- **Immediately after install:** run `pc-power start` once or log out and back in. Future boot/login cycles need no manual step.
- **Legacy migration:** package maintainer scripts replace a previous root RAPL install and remove legacy user-level files (`~/.config/systemd/user/pc-power-monitor.service`, `~/.local/bin/pc-power`, old desktop entry/app files) for regular users while preserving `~/.local/share/pc-power-monitor/data`.

Package destinations: `/usr/bin/pc-power`, `/usr/lib/pc-power-monitor/`, `/usr/lib/systemd/{system,user}/`, `/etc/systemd/*/*.wants/`, `/etc/xdg/autostart/`, `/usr/share/applications/`, `/usr/share/doc/pc-power-monitor/`.

Uninstall while keeping configuration and history:

```bash
sudo apt remove pc-power-monitor
```

### Manual installation

The manual path installs into `~/.local` and uses a user systemd unit. Do not mix it with the `.deb` installation.

```bash
./scripts/install.sh
sudo ~/.local/share/pc-power-monitor/scripts/install-rapl-helper.sh
```

The second command is the only step requiring `sudo`; it installs the C++ RAPL helper and starts it at boot. Both methods auto-start on future logins. Data is stored in `~/.local/share/pc-power-monitor/data/power.db`; configuration is in `~/.config/pc-power-monitor/config.json`.

## Usage

| Command | Purpose |
|---|---|
| `pc-power status` | Print current summary and today/week/month totals |
| `pc-power dashboard` | Open the statistics dashboard |
| `pc-power dashboard --settings` | Open the dashboard/settings window, forwarding to an existing instance |
| `pc-power start` / `stop` / `restart` | Control the user systemd service |
| `pc-power version` | Print version |

Top-bar icon:

- **Left click:** opens the menu with live total, per-component rows, today/week/month totals, **Detailed Statistics…**, **Settings…**, and **Quit**.
- The label next to the lightning bolt shows live total watts (`panel_show_watts` toggles it).
- Choosing a statistics/settings item launches the dashboard as a separate process; the panel reads `state.json` each second and shows `Live`, `Delayed`, or `Service stopped`.
- Clean exit stops the daemon; `pc-power start` brings it back.

## Configuration

`~/.config/pc-power-monitor/config.json` (also editable from the dashboard's Settings dialog):

```json
{
  "tariff_try_per_kwh": 0.0,
  "panel_show_watts": true,
  "estimates": {
    "cpu_idle_w": 10.0,
    "cpu_default_pl1_w": 100.0,
    "ram_idle_w_per_dimm": 2.2,
    "ram_load_w_per_dimm": 3.0,
    "nvme_idle_w": 1.5,
    "nvme_active_extra_w": 3.5,
    "nvme_active_throughput_mbps": 1000.0,
    "board_base_w": 14.0,
    "fans_w": 6.0,
    "vrm_loss_ratio": 0.10
  }
}
```

- `tariff_try_per_kwh`: electricity price in TRY per kWh; `0` disables cost.
- Unknown fields are ignored; invalid/negative values fall back to defaults; malformed JSON is not overwritten.
- The daemon watches the file and reloads changed settings within about one second.

## Data and accuracy

- 1-second sampling; energy is integrated as `W × dt / 3600` Wh into the local minute bucket in SQLite (`WAL` mode).
- Time deltas use the monotonic clock; gaps longer than 10 seconds are skipped rather than guessed.
- Day boundaries are local midnight; weeks start on Monday; totals include energy, active-time average, peak power, and tariff cost when configured.
- Daily and monthly totals, the last 24 hours (hourly averages), and the last 14 days (daily energy) are computed from `minute_buckets`.
- Buckets older than 400 days are pruned. There is no backfill before installation.
- Runtime state is written atomically to `$XDG_RUNTIME_DIR/pc-power-monitor/state.json`; `daemon.lock` enforces a single collector.
- Freshness labels: ≤ 3.5 s **Live**, ≤ 20 s **Delayed**, otherwise **Service stopped**.
- All data stays local; no analytics, accounts, or network calls.

## Project layout

| Path | Contents |
|---|---|
| `src/common.*` | Paths, atomic files, Turkish number/date formatting, period boundaries, logging |
| `src/config.*`, `src/json_util.*` | Validated JSON configuration |
| `src/sensors.*` | RAPL/sysfs, NVML, `/proc/stat`, meminfo, NVMe model, power sampler |
| `src/storage.*` | SQLite schema, minute buckets, period totals, series, pruning |
| `src/metrics.*`, `src/presentation.*` | Live metrics, state serialization, menu/label presentations |
| `src/icon.*`, `src/indicator.*` | Cairo lightning icon, StatusNotifierItem + DBusMenu over GDBus |
| `src/daemon.*` | Main loop, sampling, settings watcher, state writer, launch panel |
| `src/dashboard.*` | GTK4/libadwaita dashboard, settings dialog, Cairo-rendered charts |
| `src/rapl_core.*`, `src/rapl_helper_main.cpp` | Root RAPL helper |
| `src/cli.*`, `src/main.cpp` | Command-line entry point |
| `tests/` | Self-contained C++ test harness and unit tests |
| `scripts/` | Build, `.deb` packaging, manual install, RAPL helper install |
| `desktop/`, `systemd/` | Desktop entry and service unit templates |
| `packaging/` | Debian maintainer scripts, packaged units, XDG autostart entry |

## Tests

```bash
./build/pc-power-tests
# or:
ctest --test-dir build --output-on-failure
```

The suite covers formatting and period boundaries, config validation, sensor formulas and RAPL freshness, NVMe/RAM models, SQLite upserts/periods/series/retention, metrics and `state.json` round-trips, menu/icon presentation, RAPL helper behavior, and daemon ticks/settings/reload/lock behavior (**63 tests, 541 assertions**).

## Troubleshooting

```bash
systemctl --user status pc-power-monitor.service
journalctl --user -u pc-power-monitor.service -n 50 --no-pager
pc-power status
gnome-extensions info ubuntu-appindicators@ubuntu.com
sudo journalctl -u pc-power-rapl.service -n 50 --no-pager
```

- **No top-bar icon:** ensure the user service is active, `ubuntu-appindicators` is enabled, and the journal contains the SNI registration line.
- **CPU shows *Estimated*:** the root RAPL helper is not running or `/run/pc-power-monitor/rapl.json` is stale/unreadable. Check `systemctl status pc-power-rapl.service`.
- **Dashboard says service stopped:** run `pc-power start` and check the user journal.
- **Panel closes on service restart:** expected behavior is that the panel stays alive (`KillMode=process`); systemd may log a cosmetic “left-over process … Ignoring” notice.
- **Manual install after package install:** remove the legacy user files or let a `.deb` install migrate them; do not keep both installations active.

## License

[MIT](LICENSE) © 2026 Emre Öztürk.

Issues, bug reports, and pull requests are welcome via [GitHub](https://github.com/kdqemre/pc-power-monitor).
