# ViaLeap 跃迁

ViaLeap (formerly Lixteen EDA) is a native Windows x64 electronic design automation suite based on **KiCad 10.0.6** and built with C++20.

- **Version**: `1.1.2`
- **License**: GNU General Public License v3.0 or later ([LICENSE](./LICENSE))
- **Website**: [eda.lixteen.com](https://eda.lixteen.com)

---

## What changed in v1.1.2

Search shortcuts by command, abbreviation or full key combination. Use F6 for design rules and F11 for the engineering calculator. The default AD profile also adds shortcuts for copper editing, stitching vias and board outlines.

PCB editing previews copper clearance while moving tracks and vias, then refills affected zones on placement. This release also includes net-class design rules, more consistent DRC runs, improved unit conversion, single-file Altium imports and recent-project management.

## Core Capabilities

- **Single-Window Multi-Document Workbench**: Embedded schematic, PCB, 3D viewer, project tree, property inspector, and diagnostics panes inside a unified desktop frame.
- **Multi-Format Design Import**: Direct import support for Altium Designer, EasyEDA / LCSC (Standard & Pro), OrCAD, Allegro, PADS, Eagle, and native KiCad projects with self-contained project libraries.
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
│   └── build.ps1            # Windows x64 CMake + Ninja build script
├── src/
│   └── lixteen/             # ViaLeap C++20 core, workbench UI, launcher, and MCP server
├── CMakePresets.json        # Standalone C++20 core CMake presets
├── VERSION                  # Release version string
└── LICENSE                  # GNU GPLv3 license text
```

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
