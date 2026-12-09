<div align="center">

<img src="assets/sysmon.png" alt="SysMon Logo" width="132" height="132" style="border-radius: 50%;" />

# SysMon

**Modern Linux System Monitor — Crafted in C++23 with Apple HIG Aesthetics & ChartPlus (`libwxchartplus`)**

[![Version](https://img.shields.io/badge/version-1.0.0-0EA5E9?style=for-the-badge&labelColor=0B1F3A)](https://github.com/Magpiny/sysinfoviewer/releases)
[![Docs](https://img.shields.io/badge/docs-live%20showcase-38BDF8?style=for-the-badge&labelColor=0B1F3A)](https://magpiny.github.io/sysinfoviewer/)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-38BDF8?style=for-the-badge&labelColor=0B1F3A)](https://isocpp.org/)
[![ChartPlus](https://img.shields.io/badge/charts-libwxchartplus-0EA5E9?style=for-the-badge&labelColor=0B1F3A)](https://github.com/Magpiny/chartplus)
[![License](https://img.shields.io/badge/license-MIT-38BDF8?style=for-the-badge&labelColor=0B1F3A)](LICENSE)

*The ground-up successor to `sysinfoviewer` (`main` branch, sunset at `v0.3.4`).*

</div>

---

## Overview

**SysMon** (`sysmon`) is a fast, native Linux system monitor designed around **Apple Human Interface Guidelines (HIG)** principles using a restrained **Navy Blue (`#0B1F3A`)**, **Light Blue (`#38BDF8` / `#0EA5E9`)**, and **Smoke White (`#F5F7FA`)** visual language.

Every chart in SysMon — from real-time CPU/RAM/Disk doughnuts to rolling network throughput, per-core load bars, and the interactive multi-ring **Disk Usage Sunburst** — is rendered natively via **[ChartPlus (`libwxchartplus`)](https://github.com/Magpiny/chartplus)**.

---

## Showcase

### 1. System Information (`Ctrl+1`)
*Live CPU, Memory (Used / Cached / Free + Swap), Primary Storage doughnuts, OS identity with distro emblem, and Battery & Power telemetry.*

![SysMon — System Information](assets/tab1.png)

### 2. Processes (`Ctrl+2`)
*Live searchable, sortable process table with application icons, auto-refresh, `SIGTERM` / `SIGKILL` controls, and CSV export.*

![SysMon — Processes](assets/tab2.png)

### 3. Disk Usage — Interactive Sunburst (`Ctrl+3`)
*Multi-threaded C++23 background scanner (196.75 GB / 757k items scanned in ~529 ms) paired with a concentric ChartPlus Sunburst and drill-down breakdown.*

![SysMon — Disk Usage Sunburst](assets/tab3.png)

### 4. Miscellaneous Hardware & Telemetry (`Ctrl+4`)
*Per-core CPU load bars, 60-second rolling network throughput, physical storage utilization, EDID display details, DMI motherboard/BIOS, and ALSA audio devices.*

![SysMon — Miscellaneous Hardware & Telemetry](assets/tab4.png)

### 5. Installed Applications (`Ctrl+5`)
*Cross-distro package browser (`pacman`, `dpkg`, `rpm`) with instant search, clickable project URLs, and full package detail inspection.*

![SysMon — Installed Applications](assets/tab5.png)

---

## Key Features

### 1. System Information (`Ctrl+1`)
- **Processor Doughnut**: Real-time `/proc/stat` CPU utilization, physical/logical core count, average clock frequency (MHz), and 1/5/15-minute load averages.
- **Memory & Swap Doughnut**: Accurate `/proc/meminfo` breakdown separating **Used**, **Cached**, and **Free** memory plus Swap telemetry.
- **Primary Storage Doughnut**: Root partition usage paired with physical drive vendor, model, and capacity.
- **Operating System & Power**: Distribution, kernel release, architecture, desktop environment, uptime, live clock, and **Battery & Power** telemetry (`sysfs` + `upower`) with a ChartPlus charge/health bar chart.

### 2. Processes (`Ctrl+2`)
- Live searchable, multi-column sortable process table (Name, PID, User, CPU %, RAM %, Memory, CPU Time, Command).
- Auto-refresh toggle (3 s), one-click **End Process (`SIGTERM`)**, **Force Kill (`SIGKILL`)**, right-click context menu, process detail inspector, and **Export to CSV**.

### 3. Disk Usage — Interactive Sunburst (`Ctrl+3`)
- **Multi-Ring ChartPlus Sunburst Chart** showing how storage is distributed across mounted partitions and nested directories, labelled with human-readable sizes.
- **Partition Selector** populated from real mounted filesystems (`/proc/mounts`), plus **Browse Folder…**, **Up**, **Rescan**, and **Cancel** controls.
- **Non-blocking Background Scanner**: Traverses same-filesystem (`st_dev`) directories off the UI thread with instant cancellation.
- **Drill-Down Breakdown Table**: Double-click any folder to zoom its Sunburst; right-click to open in your file manager or copy its full path.

### 4. Miscellaneous Hardware & Telemetry (`Ctrl+4`)
- **Network & Live Throughput**: Interface, IP, MAC, gateway, status, and a 60-second rolling ChartPlus area/line throughput chart (Download & Upload KB/s).
- **Display & EDID**: Desktop environment, monitor count, resolution, physical screen size, refresh rate, color depth, backlight brightness, and EDID panel identity via `libdrm`.
- **Storage Devices**: Physical block devices (`lsblk`) with a ChartPlus utilization bar chart, transport type (NVMe/SATA/USB), SSD/HDD classification, and mount points.
- **CPU & GPU Hardware**: Live per-core CPU load ChartPlus bar chart plus GPU vendor, model, driver, and VRAM detection.
- **Audio Devices (ALSA)** & **Motherboard / BIOS (DMI)**.

### 5. Installed Applications (`Ctrl+5`)
- Cross-distro package browser automatically detecting **`pacman`** (Arch/CachyOS/Manjaro), **`dpkg`** (Ubuntu/Debian/Mint), or **`rpm`** (Fedora/RHEL/AlmaLinux).
- Background loading, instant live search, sortable columns, package detail dialog, and homepage launcher.

---

## Installation

### Arch Linux / CachyOS / Manjaro (AUR)
```bash
yay -S sysinfoviewer
# Launches as `sysmon`
```

### Ubuntu / Debian / Linux Mint (`.deb`)
Download the latest `sysmon_1.0.0_amd64.deb` from [GitHub Releases](https://github.com/Magpiny/sysinfoviewer/releases):
```bash
sudo apt install ./sysmon_1.0.0_amd64.deb
```

### Fedora / RHEL / AlmaLinux (`.rpm`)
Download the latest `sysmon-1.0.0-1.x86_64.rpm` from [GitHub Releases](https://github.com/Magpiny/sysinfoviewer/releases):
```bash
sudo dnf install ./sysmon-1.0.0-1.x86_64.rpm
```

### Universal Linux (`AppImage`)
```bash
chmod +x SysMon-1.0.0-x86_64.AppImage
./SysMon-1.0.0-x86_64.AppImage
```

---

## Building from Source

### Prerequisites
- C++23 compiler (`g++ >= 14` or `clang++ >= 18`)
- `cmake >= 3.28` (`4.2+` for ChartPlus), `pkg-config`, `git`
- `wxWidgets 3.2+` (`core`, `base`, `xrc`, `xml`)
- `Boost` headers (`boost`) — required by `chartplus`
- `libcurl`, `alsa-lib`, `libdrm`

### Build
```bash
git clone --branch fresh https://github.com/Magpiny/sysinfoviewer.git sysmon
cd sysmon
./build.sh
./build/sysmon
```

> CMake automatically uses a sibling `../chartrplus` checkout if present, or fetches `Magpiny/chartplus` (`v0.1.9`) via `FetchContent`.

---

## Keyboard Shortcuts

| Shortcut | Action |
| :--- | :--- |
| `Ctrl+1` .. `Ctrl+5` | Switch between the 5 monitor tabs |
| `F5` | Refresh all telemetry panels |
| `Ctrl+Q` | Quit SysMon |

---

## Legacy Branch Note

The original `sysinfoviewer` (`v0.3.4`) is preserved as a sunset legacy archive on the [`main`](https://github.com/Magpiny/sysinfoviewer/tree/main) branch. All active development now lives on the **`fresh`** branch as **SysMon**.

---

## License

Licensed under the [MIT License](LICENSE).
