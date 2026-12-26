# ViaLeap 跃迁 (`macos` Branch)

ViaLeap (formerly Lixteen EDA) is an electronic design automation suite based on **KiCad 10.0.6** and built with C++20. This `macos` branch syncs upstream **v1.1.2** (`ff57584b`) and adds native **macOS Apple Silicon (`arm64`)** GUI support along with native **PADS binary (`.pcb` / `.sch`)** direct import.

- **Version**: `1.1.2`
- **License**: GNU General Public License v3.0 or later ([LICENSE](./LICENSE))
- **Website**: [eda.lixteen.com](https://eda.lixteen.com)

---

## What changed in v1.1.2 + `macos` Branch

- **Upstream v1.1.2**: Search shortcuts by command, abbreviation, or full key combination (F6 for design rules, F11 for the engineering calculator, expanded AD shortcuts for copper editing, stitching vias, and board outlines). PCB editing previews copper clearance while moving tracks and vias, then refills affected zones on placement. Also adds net-class design rules, more consistent DRC runs, improved unit conversion, single-file Altium imports, and recent-project management.
- **Native macOS Apple Silicon (`arm64`) Port**: Full desktop parity including single-window `NSView` editor embedding (`src/lixteen/kicad_wb/lixteen_macos_embed.{h,mm}`), Keychain E2EE Cloud Sync, native AVFoundation MP4 export, CoreText UI fonts, macOS crash diagnostics, Git/Codex/AI CLI integration, and self-contained `.app` relocation + ad-hoc signing (`scripts/build-macos-gui.sh`).
- **Native PADS Binary Direct Importer**: Backported official KiCad GPLv3 C++ PADS Layout binary (`.pcb`, versions `0x2017`–`0x2027`) and PADS Logic binary (`.sch`, versions `v12`/`v13`) importers, wired into ViaLeap Smart Import and Combined Import alongside ASCII PADS `.asc`/`.txt` with GB18030/CP936 decoding.
- **OrCAD Importer Fixes**: Improved multi-page / off-page connector handling, named-pin preservation, and zero-length stub pin recovery.

## Core Capabilities

- **Single-Window Multi-Document Workbench**: Embedded schematic, PCB, 3D viewer, project tree, property inspector, and diagnostics panes inside a unified desktop frame.
- **Multi-Format Design Import**: Direct import support for Altium Designer, EasyEDA / LCSC (Standard & Pro), OrCAD, Allegro, PADS (ASCII `.asc`/`.txt` & native binary `.pcb`/`.sch`), Eagle, and native KiCad projects with self-contained project libraries.
- **Schematic, PCB & 3D Engineering Tools**: Unified library & part studio, stackup/impedance calculator, rigid-flex 3D modeling, DRC/ERC rule studio, one-click fabrication export (Gerber/Excellon/BOM/CPL), and optional AI/MCP integration.

---

## Repository Structure

```text
Lixteen_Eda_Public/
├── assets/
│   ├── brand/               # Startup artwork for all three themes
│   ├── fonts/               # Bundled UI/canvas fonts (Resource Han Rounded CN, etc.) and licenses
│   ├── help/                # Offline interactive help center (F1)
│   └── icons/               # Application icon resources
├── cmake/
│   └── vcpkg-overlays/      # Windows build compatibility port overlays
├── engine/
│   └── kicad/               # Customized KiCad 10.0.6 C++ engine source
├── scripts/
│   ├── bootstrap.ps1        # Windows x64 toolchain bootstrapper (SWIG / gettext / vcpkg)
│   ├── build.ps1            # Windows x64 CMake + Ninja build script
│   └── build-macos-gui.sh   # macOS Apple Silicon (arm64) in-tree GUI build, sign & DMG script
├── src/
│   └── lixteen/             # ViaLeap C++20 core, workbench UI, launcher, and MCP server
├── CMakePresets.json        # Standalone C++20 core CMake presets
├── VERSION                  # Release version string
└── LICENSE                  # GNU GPLv3 license text
```

---

## Building from Source (macOS Apple Silicon `arm64`)

### Prerequisites

- macOS 13.0+ on Apple Silicon (`arm64`)
- Xcode Command Line Tools (`xcode-select --install`)
- [Homebrew](https://brew.sh/) (`/opt/homebrew/bin/brew`)

### Full Build, Install & DMG Package

```bash
git clone -b macos https://github.com/jasperduan8-byte/Lixteen_Eda_Public.git
cd Lixteen_Eda_Public
./scripts/build-macos-gui.sh
```

This installs Homebrew build dependencies, builds KiCad 10.0.6 + ViaLeap Workbench into `.local/build-macos-gui/`, relocates all dylibs into a standalone `Lixteen-EDA.app`, performs inside-out ad-hoc signing, installs via non-cloned `tar` copy to `/Applications/Lixteen-EDA.app`, runs smoke tests, and outputs `dist/ViaLeap-v1.1.0-macOS-arm64.dmg`.

### Fast Incremental Rebuild (After Code Changes)

```bash
./scripts/build-macos-gui.sh --fast
```

Use `--no-install` to skip updating `/Applications/Lixteen-EDA.app`, or `--no-dmg` to skip DMG packaging.

---

## Building from Source (Windows x64)

### Prerequisites

- Windows 10 / 11 (x64)
- Visual Studio 2022 (with **Desktop development with C++**, CMake, Ninja, Windows SDK)
- Git
- At least 50 GB free disk space (build caches and vcpkg artifacts are kept inside `.local/`)

### 1. Bootstrap Build Toolchain (First Time Only)

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\bootstrap.ps1
```

This verifies the Visual Studio 2022 MSVC x64 environment, downloads and verifies SWIG 4.3.1 and gettext 0.21 into `.local\toolchain\`, and initializes the pinned `vcpkg` baseline.

### 2. Build ViaLeap C++20 Core Standalone (Fast Check)

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Mode Standalone
```

### 3. Build Full Engine (KiCad 10.0.6 + ViaLeap Workbench)

```powershell
# Configure and install vcpkg dependencies only
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Mode ConfigureOnly

# Full Release build
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1 -Mode Full
```

Build outputs are placed under `.local\build\x64-Release\`.

---

## License

ViaLeap is derived from **KiCad** and is distributed under the **GNU General Public License v3.0 or later (GPLv3)**. See [LICENSE](./LICENSE) for full terms. Third-party font licenses are included in [assets/fonts/LICENSE-FONTS.txt](./assets/fonts/LICENSE-FONTS.txt).
