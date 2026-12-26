#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'EOF'
Usage: ./scripts/build-macos-gui.sh [options]

Build, relocate, ad-hoc sign, and optionally install/package ViaLeap (Lixteen-EDA.app)
directly from this repository on Apple Silicon (macOS arm64).

Options:
  --fast        Incremental build: skip brew install, reuse Ninja build dir, skip DMG
  --clean       Remove .local/build-macos-gui before configuring
  --no-install  Skip installing to /Applications/Lixteen-EDA.app
  --no-dmg      Skip creating dist/ViaLeap-v<VERSION>-macOS-arm64.dmg
  -h, --help    Show this help message
EOF
}

FAST_MODE=0
CLEAN_BUILD=0
DO_INSTALL=1
DO_DMG=1

for arg in "$@"; do
  case "${arg}" in
    --fast) FAST_MODE=1 ;;
    --clean) CLEAN_BUILD=1 ;;
    --no-install) DO_INSTALL=0 ;;
    --no-dmg) DO_DMG=0 ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "[ERROR] Unknown option: ${arg}"
      usage
      exit 1
      ;;
  esac
done

if [ "${FAST_MODE}" -eq 1 ]; then
  DO_DMG=0
fi

if [ "$(uname -s)" != "Darwin" ] || [ "$(uname -m)" != "arm64" ]; then
  echo "[ERROR] This script must be run on an Apple Silicon (arm64) Mac."
  exit 1
fi

export PATH="/opt/homebrew/bin:/opt/homebrew/sbin:${PATH}"
if ! command -v brew >/dev/null 2>&1; then
  echo "[ERROR] Homebrew not found in PATH (/opt/homebrew/bin/brew). Please install Homebrew first."
  exit 1
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO_ROOT}"

APP_VERSION="$(tr -d '[:space:]' < "${REPO_ROOT}/VERSION" 2>/dev/null || echo "1.1.2")"
LOCAL_DIR="${REPO_ROOT}/.local"
BUILD_DIR="${LOCAL_DIR}/build-macos-gui"
INSTALL_DIR="${LOCAL_DIR}/install-macos-gui"
DMG_STAGE="${LOCAL_DIR}/dmg-stage"
ICON_TMP="${LOCAL_DIR}/tmp-icon"
DIST_DIR="${REPO_ROOT}/dist"

mkdir -p "${LOCAL_DIR}"

if [ "${CLEAN_BUILD}" -eq 1 ]; then
  echo "[INFO] Cleaning build directory: ${BUILD_DIR}"
  rm -rf "${BUILD_DIR}"
fi

REBUILD_LABEL="full"
if [ "${FAST_MODE}" -eq 1 ]; then
  REBUILD_LABEL="fast incremental"
fi
echo "=== ViaLeap v${APP_VERSION} macOS arm64 In-Tree Build (${REBUILD_LABEL}) ==="

if [ "${FAST_MODE}" -eq 0 ]; then
  echo "=== [1/6] Installing / Verifying Homebrew Dependencies ==="
  export HOMEBREW_NO_AUTO_UPDATE=1
  export HOMEBREW_NO_INSTALL_CLEANUP=1
  brew install \
    cmake ninja ccache pkg-config swig gettext \
    boost cairo pixman harfbuzz fontconfig freetype \
    glm opencascade icu4c libgit2 nng protobuf zstd \
    libngspice python@3.11 unixodbc glew wxwidgets
else
  echo "=== [1/6] Skipping Homebrew Install (--fast mode) ==="
fi

echo "=== [2/6] Configuring KiCad 10.0.6 + ViaLeap Workbench (macOS arm64) ==="
ccache -M 6G
ccache -z

BREW_PREFIX="$(brew --prefix)"
PY_PREFIX="$(brew --prefix python@3.11)"
PY_FW="${PY_PREFIX}/Frameworks/Python.framework"
PY_VER="3.11"
PY_EXE="${PY_FW}/Versions/${PY_VER}/bin/python${PY_VER}"
if [ ! -x "${PY_EXE}" ]; then
  PY_EXE="${PY_PREFIX}/bin/python${PY_VER}"
fi
PY_INC="${PY_FW}/Versions/${PY_VER}/include/python${PY_VER}"
PY_LIB="${PY_FW}/Versions/${PY_VER}/Python"
if [ ! -f "${PY_LIB}" ]; then
  PY_LIB="${PY_FW}/Versions/${PY_VER}/lib/libpython${PY_VER}.dylib"
fi
test -x "${PY_EXE}" && test -d "${PY_INC}" && test -f "${PY_LIB}"

NGSPICE_PREFIX="$(brew --prefix libngspice)"
OCC_PREFIX="$(brew --prefix opencascade)"
GETTEXT_PREFIX="$(brew --prefix gettext)"
ICU_PREFIX="$(brew --prefix icu4c)"
WX_PREFIX="$(brew --prefix wxwidgets)"

export PATH="${GETTEXT_PREFIX}/bin:${PY_FW}/Versions/${PY_VER}/bin:${BREW_PREFIX}/bin:${PATH}"
export PKG_CONFIG_PATH="${NGSPICE_PREFIX}/lib/pkgconfig:${ICU_PREFIX}/lib/pkgconfig:${BREW_PREFIX}/lib/pkgconfig:${PKG_CONFIG_PATH:-}"

PREFIX_PATHS="${BREW_PREFIX};${OCC_PREFIX};${NGSPICE_PREFIX};${GETTEXT_PREFIX};${ICU_PREFIX};${WX_PREFIX};$(brew --prefix protobuf);$(brew --prefix abseil);$(brew --prefix unixodbc)"

IPC_API_FLAG="OFF"
if [ "${LIXTEEN_ENABLE_KICAD_IPC_API:-0}" = "1" ]; then
  IPC_API_FLAG="ON"
elif command -v pkg-config >/dev/null 2>&1 && pkg-config --exists nng; then
  NNG_VER="$(pkg-config --modversion nng 2>/dev/null || echo "2.0")"
  if [[ "${NNG_VER}" == 1.* ]]; then
    IPC_API_FLAG="ON"
  fi
fi

if [ "${FAST_MODE}" -eq 0 ] || [ ! -f "${BUILD_DIR}/build.ninja" ]; then
  cmake -S "${REPO_ROOT}/engine/kicad" \
        -B "${BUILD_DIR}" \
        -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="${INSTALL_DIR}" \
        -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
        -DCMAKE_PREFIX_PATH="${PREFIX_PATHS}" \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache \
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DPYTHON_FRAMEWORK="${PY_FW}" \
        -DPYTHON_EXECUTABLE="${PY_EXE}" \
        -DPYTHON_INCLUDE_DIR="${PY_INC}" \
        -DPYTHON_LIBRARY="${PY_LIB}" \
        -DNGSPICE_ROOT_DIR="${NGSPICE_PREFIX}" \
        -DNGSPICE_LIBRARY="${NGSPICE_PREFIX}/lib/libngspice.0.dylib" \
        -DNGSPICE_LIB_NAME="ngspice" \
        -DOCC_INCLUDE_DIR="${OCC_PREFIX}/include/opencascade" \
        -DOCC_LIBRARY_DIR="${OCC_PREFIX}/lib" \
        -DwxWidgets_CONFIG_EXECUTABLE="${WX_PREFIX}/bin/wx-config" \
        -DKICAD_VERSION_EXTRA="Lixteen-${APP_VERSION}" \
        -DKICAD_BUILD_QA_TESTS=OFF \
        -DKICAD_INSTALL_DEMOS=OFF \
        -DKICAD_SCRIPTING_WXPYTHON=OFF \
        -DKICAD_USE_SENTRY=OFF \
        -DKICAD_UPDATE_CHECK=OFF \
        -DKICAD_IPC_API="${IPC_API_FLAG}" \
        -DKICAD_BUILD_I18N=ON \
        -DKICAD_APPLE_MAKE_RELOCATEABLE_BUNDLE=OFF \
        -DKICAD_OSX_CODESIGN=OFF
else
  echo "[INFO] Reusing existing Ninja build directory (--fast mode; CMake auto-reconfigures if CMakeLists changed)."
fi

NCPU="$(sysctl -n hw.ncpu)"
echo "=== [3/6] Building & Installing (using ${NCPU} CPU cores) ==="
cmake --build "${BUILD_DIR}" --parallel "${NCPU}"
ccache -s

rm -rf "${INSTALL_DIR}"
sed -i '' '/signing\/cmake_install.cmake/d' "${BUILD_DIR}/cmake_install.cmake"
cmake --install "${BUILD_DIR}" --prefix "${INSTALL_DIR}"

echo "=== [4/6] Branding, Relocating ALL Dylibs & Ad-Hoc Codesigning ==="
APP_DIR="${INSTALL_DIR}/Lixteen-EDA.app"
if [ -d "${INSTALL_DIR}/KiCad.app" ]; then
  mv "${INSTALL_DIR}/KiCad.app" "${APP_DIR}"
fi
test -d "${APP_DIR}"

if [ -d "${APP_DIR}/Contents/PlugIns/sim" ]; then
  find "${APP_DIR}/Contents/PlugIns/sim" -mindepth 1 -maxdepth 1 \
    ! -name "ngspice" ! -name "*.cm" ! -name "libngspice*.dylib" \
    -exec rm -rf {} + || true
fi
find "${APP_DIR}" -type l ! -exec test -e {} \; -print -delete || true
rm -rf "${APP_DIR}/Contents/MacOS/Python" "${APP_DIR}/Contents/Applications/"*.app/Contents/MacOS/Python || true
if [ -d "${APP_DIR}/Contents/Frameworks/Python.framework/Versions/3.11" ]; then
  rm -rf "${APP_DIR}/Contents/Frameworks/Python.framework/Versions/Current"
  ln -s "3.11" "${APP_DIR}/Contents/Frameworks/Python.framework/Versions/Current"
fi

for tool in lixteen-mcp-server lixteen-compute-cli; do
  if [ -f "${BUILD_DIR}/lixteen/${tool}" ]; then
    cp -f "${BUILD_DIR}/lixteen/${tool}" "${APP_DIR}/Contents/MacOS/${tool}"
    chmod +x "${APP_DIR}/Contents/MacOS/${tool}"
  fi
done
if [ -d "${REPO_ROOT}/assets/fonts" ]; then
  mkdir -p "${APP_DIR}/Contents/SharedSupport/fonts"
  cp -R "${REPO_ROOT}/assets/fonts/"* "${APP_DIR}/Contents/SharedSupport/fonts/"
fi
if [ -d "${REPO_ROOT}/assets/brand" ]; then
  mkdir -p "${APP_DIR}/Contents/SharedSupport/brand"
  cp -R "${REPO_ROOT}/assets/brand/"* "${APP_DIR}/Contents/SharedSupport/brand/"
fi
if [ -d "${REPO_ROOT}/assets/help" ]; then
  mkdir -p "${APP_DIR}/Contents/SharedSupport/help"
  cp -R "${REPO_ROOT}/assets/help/"* "${APP_DIR}/Contents/SharedSupport/help/"
fi
if [ -d "${REPO_ROOT}/assets/prompts" ]; then
  mkdir -p "${APP_DIR}/Contents/SharedSupport/prompts"
  cp -R "${REPO_ROOT}/assets/prompts/"* "${APP_DIR}/Contents/SharedSupport/prompts/"
fi

BUILD_GIT_SHA="$(git rev-parse --short=12 HEAD 2>/dev/null || echo unknown)"
BUILD_UTC_ISO="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
HOTFIX_REV="${LIXTEEN_HOTFIX_REV:-0}"
mkdir -p "${APP_DIR}/Contents/SharedSupport"
cat > "${APP_DIR}/Contents/SharedSupport/BUILD_MANIFEST.json" <<EOF
{
  "app": "ViaLeap (Lixteen EDA)",
  "version": "${APP_VERSION}",
  "hotfix_rev": ${HOTFIX_REV},
  "platform": "macos-arm64",
  "git_sha": "${BUILD_GIT_SHA}",
  "built_at_utc": "${BUILD_UTC_ISO}"
}
EOF

/usr/libexec/PlistBuddy -c "Set :CFBundleName ViaLeap" "${APP_DIR}/Contents/Info.plist" || true
/usr/libexec/PlistBuddy -c "Add :CFBundleDisplayName string ViaLeap" "${APP_DIR}/Contents/Info.plist" 2>/dev/null || \
  /usr/libexec/PlistBuddy -c "Set :CFBundleDisplayName ViaLeap" "${APP_DIR}/Contents/Info.plist" || true
/usr/libexec/PlistBuddy -c "Set :CFBundleShortVersionString ${APP_VERSION}" "${APP_DIR}/Contents/Info.plist" || true
/usr/libexec/PlistBuddy -c "Set :CFBundleVersion ${APP_VERSION}" "${APP_DIR}/Contents/Info.plist" || true
/usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier com.lixteen.eda" "${APP_DIR}/Contents/Info.plist" || true
/usr/libexec/PlistBuddy -c "Add :NSHumanReadableCopyright string 'Copyright © Lixteen EDA. All rights reserved.'" "${APP_DIR}/Contents/Info.plist" 2>/dev/null || \
  /usr/libexec/PlistBuddy -c "Set :NSHumanReadableCopyright 'Copyright © Lixteen EDA. All rights reserved.'" "${APP_DIR}/Contents/Info.plist" || true

if [ -f "${REPO_ROOT}/assets/icons/lixteen_app.ico" ]; then
  rm -rf "${ICON_TMP}"
  mkdir -p "${ICON_TMP}/app.iconset"
  if sips -s format png "${REPO_ROOT}/assets/icons/lixteen_app.ico" --out "${ICON_TMP}/base.png" >/dev/null 2>&1; then
    for sz in 16 32 128 256 512; do
      sips -z "${sz}" "${sz}" "${ICON_TMP}/base.png" --out "${ICON_TMP}/app.iconset/icon_${sz}x${sz}.png" >/dev/null 2>&1 || true
      sz2=$((sz * 2))
      sips -z "${sz2}" "${sz2}" "${ICON_TMP}/base.png" --out "${ICON_TMP}/app.iconset/icon_${sz}x${sz}@2x.png" >/dev/null 2>&1 || true
    done
    iconutil -c icns "${ICON_TMP}/app.iconset" -o "${APP_DIR}/Contents/Resources/kicad.icns" 2>/dev/null || true
  fi
  rm -rf "${ICON_TMP}"
fi

NGSPICE_LIB="${NGSPICE_PREFIX}/lib/libngspice.0.dylib"
if [ -f "${NGSPICE_LIB}" ] && [ ! -f "${APP_DIR}/Contents/Frameworks/libngspice.0.dylib" ]; then
  cp -fL "${NGSPICE_LIB}" "${APP_DIR}/Contents/Frameworks/libngspice.0.dylib"
  chmod 755 "${APP_DIR}/Contents/Frameworks/libngspice.0.dylib"
fi
mkdir -p "${APP_DIR}/Contents/MacOS/lib"
ln -sf "../../Frameworks/libngspice.0.dylib" "${APP_DIR}/Contents/MacOS/lib/libngspice.0.dylib"

python3 - "${APP_DIR}" <<'PY'
import os, shutil, subprocess, sys
from pathlib import Path

app_dir = Path(sys.argv[1]).resolve()
fw_dir = app_dir / "Contents" / "Frameworks"
fw_dir.mkdir(parents=True, exist_ok=True)

def is_macho(p: Path) -> bool:
    if p.is_symlink() or not p.is_file() or p.suffix in (".o", ".a"):
        return False
    try:
        with open(p, "rb") as f:
            magic = f.read(4)
        return magic in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca")
    except Exception:
        return False

def get_deps(p: Path):
    out = subprocess.check_output(["otool", "-L", str(p)], text=True)
    return [line.strip().split(" ")[0] for line in out.splitlines()[1:] if line.strip()]

def get_install_id(p: Path):
    out = subprocess.check_output(["otool", "-D", str(p)], text=True)
    lines = [l.strip() for l in out.splitlines() if l.strip()]
    return lines[1] if len(lines) >= 2 else ""

def get_rpaths(p: Path):
    out = subprocess.check_output(["otool", "-l", str(p)], text=True)
    rpaths, lines = [], out.splitlines()
    for i, line in enumerate(lines):
        if "cmd LC_RPATH" in line:
            for j in range(i + 1, min(i + 6, len(lines))):
                s = lines[j].strip()
                if s.startswith("path "):
                    rpaths.append(s[5:].split(" (offset")[0].strip())
                    break
    return rpaths

def find_all_macho():
    res = []
    for root, _, files in os.walk(app_dir):
        for fn in files:
            p = Path(root) / fn
            if is_macho(p):
                res.append(p)
    return res

hb_index = {}
for root_dir in [Path("/opt/homebrew/lib"), Path("/opt/homebrew/opt")]:
    if root_dir.exists():
        for p in root_dir.glob("*.dylib"):
            hb_index.setdefault(p.name, p.resolve())
        if root_dir.name == "opt":
            for p in root_dir.glob("*/lib/*.dylib"):
                hb_index.setdefault(p.name, p.resolve())

# Map every alias/symlink dylib name -> real canonical filename in Contents/Frameworks
# so every LC_LOAD_DYLIB matches target LC_ID_DYLIB byte-for-byte. Without this,
# macOS dyld4 maps a second uninitialized copy of libwx_* when dlopen'ing *.kiface,
# leaving wxThePrintPaperDatabase == NULL in _eeschema.kiface.
canon_map = {}

def refresh_fw_canon_map():
    for entry in fw_dir.iterdir():
        if entry.name.endswith(".dylib") or ".dylib" in entry.name:
            try:
                real = entry.resolve()
                if real.is_file() and real.parent == fw_dir:
                    canon_map[entry.name] = real.name
            except Exception:
                pass

refresh_fw_canon_map()

copied_count = 0
for _round in range(15):
    added = 0
    for m in find_all_macho():
        for dep in get_deps(m):
            if "Python.framework" in dep or dep.startswith("/System/") or dep.startswith("/usr/lib/"):
                continue
            base = Path(dep).name
            if not base.endswith(".dylib"):
                continue
            src = None
            if dep.startswith("/opt/homebrew/") or dep.startswith("/usr/local/"):
                cand = Path(dep)
                if cand.exists():
                    src = cand.resolve()
            elif dep.startswith("@loader_path/"):
                rel_cand = m.parent / dep[len("@loader_path/"):]
                if rel_cand.exists():
                    real_rel = rel_cand.resolve()
                    if real_rel.parent == fw_dir:
                        canon_map[base] = real_rel.name
                        continue
                elif base in hb_index:
                    src = hb_index[base].resolve()
            elif dep.startswith("@rpath/"):
                fw_cand = fw_dir / base
                if fw_cand.exists():
                    real_fw = fw_cand.resolve()
                    if real_fw.parent == fw_dir:
                        canon_map[base] = real_fw.name
                        continue
                if base in hb_index:
                    src = hb_index[base].resolve()
            if src is not None and src.exists():
                canon_name = src.name
                canon_map[base] = canon_name
                canon_map[canon_name] = canon_name
                dst = fw_dir / canon_name
                if not dst.exists():
                    shutil.copy2(src, dst)
                    os.chmod(dst, 0o755)
                    added += 1
                    copied_count += 1
                if base != canon_name:
                    alias_path = fw_dir / base
                    if not alias_path.exists() and not alias_path.is_symlink():
                        os.symlink(canon_name, alias_path)
    if added == 0:
        break

refresh_fw_canon_map()

all_machos = find_all_macho()
print(f"[INFO] Relocating {len(all_machos)} Mach-O files (copied {copied_count} Homebrew dylibs)...")
for m in all_machos:
    os.chmod(m, 0o755)
    old_id = get_install_id(m)
    deps, rpaths = get_deps(m), get_rpaths(m)
    rel_fw = os.path.relpath(fw_dir, m.parent)
    desired_rpath = "@loader_path" if rel_fw == "." else f"@loader_path/{rel_fw}"
    py_rpath = f"{desired_rpath}/Python.framework" if rel_fw != "." else "@loader_path/Python.framework"
    for rp in rpaths:
        if rp.startswith("/opt/homebrew") or rp.startswith("/usr/local") or rp.startswith("/Users/"):
            subprocess.run(["install_name_tool", "-delete_rpath", rp, str(m)], check=False)
    if desired_rpath not in rpaths:
        subprocess.run(["install_name_tool", "-add_rpath", desired_rpath, str(m)], check=False)
    if py_rpath not in rpaths and "Python.framework" not in str(m):
        subprocess.run(["install_name_tool", "-add_rpath", py_rpath, str(m)], check=False)
    my_new_id = ""
    if m.suffix in (".dylib", ".so", ".kiface"):
        my_new_id = f"@rpath/{m.name}"
        subprocess.run(["install_name_tool", "-id", my_new_id, str(m)], check=False)
    elif m.name == "Python" and "Python.framework" in str(m):
        idx = str(m).find("Python.framework")
        my_new_id = f"@rpath/{str(m)[idx:]}"
        subprocess.run(["install_name_tool", "-id", my_new_id, str(m)], check=False)
    changes = []
    seen_deps = set()
    for idx_d, dep in enumerate(deps):
        if idx_d == 0 and old_id and dep == old_id:
            continue
        if dep in seen_deps:
            continue
        seen_deps.add(dep)
        if dep.startswith("/System/") or dep.startswith("/usr/lib/"):
            continue
        if "Python.framework" in str(m) and dep.startswith("@loader_path/"):
            continue
        new_dep = None
        if "Python.framework" in dep:
            if dep.startswith("/opt/homebrew/") or dep.startswith("/usr/local/") or dep.startswith("/Users/"):
                new_dep = "@rpath/" + dep[dep.find("Python.framework"):]
        else:
            dep_base = Path(dep).name
            canon_name = canon_map.get(dep_base, dep_base)
            target_file = fw_dir / canon_name
            if target_file.is_file() and not target_file.is_symlink():
                new_dep = f"@rpath/{canon_name}"
            elif dep.startswith("/opt/homebrew/") or dep.startswith("/usr/local/") or dep.startswith("/Users/"):
                new_dep = f"@rpath/{canon_name}"
        if new_dep and dep != new_dep and new_dep != my_new_id:
            changes.extend(["-change", dep, new_dep])
    if changes:
        subprocess.run(["install_name_tool", *changes, str(m)], check=True)

bad = []
mismatched_ids = []
fw_ids = {}
for entry in fw_dir.iterdir():
    if is_macho(entry):
        fw_ids[entry.name] = get_install_id(entry)

for m in all_machos:
    m_id = get_install_id(m)
    for idx_d, dep in enumerate(get_deps(m)):
        if idx_d == 0 and m_id and dep == m_id:
            continue
        if "/opt/homebrew/" in dep or "/usr/local/" in dep or "/Users/" in dep:
            bad.append((str(m.relative_to(app_dir)), dep))
        if dep.startswith("@rpath/") and "Python.framework" not in dep:
            ref_name = dep[len("@rpath/"):]
            ref_path = fw_dir / ref_name
            if ref_path.is_symlink():
                mismatched_ids.append((str(m.relative_to(app_dir)), dep, f"SYMLINK->{ref_path.resolve().name}"))
            elif ref_name in fw_ids and fw_ids[ref_name] != dep:
                mismatched_ids.append((str(m.relative_to(app_dir)), dep, f"ID={fw_ids[ref_name]}"))
    for rp in get_rpaths(m):
        if "/opt/homebrew" in rp or "/usr/local" in rp or "/Users/" in rp:
            bad.append((str(m.relative_to(app_dir)), f"RPATH:{rp}"))
if bad:
    print("[FAIL] Remaining absolute paths:", bad[:20])
    sys.exit(1)
if mismatched_ids:
    print("[FAIL] Symlink or LC_ID_DYLIB mismatched @rpath refs:", mismatched_ids[:20])
    sys.exit(1)
print("[OK] Verified ZERO external Homebrew/user paths and 100% canonical LC_LOAD_DYLIB == LC_ID_DYLIB match across all Mach-O files.")
PY

# Materialize fresh non-cloned inodes and strip stale linker-signed blobs before ad-hoc signing
# so Apple Silicon AMFI never terminates binaries with SIGKILL.
python3 - "${APP_DIR}" <<'PY'
import os, shutil, subprocess, sys
from pathlib import Path

app_dir = Path(sys.argv[1]).resolve()

def is_macho(p: Path) -> bool:
    if p.is_symlink() or not p.is_file() or p.suffix in (".o", ".a"):
        return False
    try:
        with open(p, "rb") as f:
            magic = f.read(4)
        return magic in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca")
    except Exception:
        return False

machos = []
for root, _, files in os.walk(app_dir):
    for fn in files:
        p = Path(root) / fn
        if is_macho(p):
            machos.append(p)

machos.sort(key=lambda p: len(p.parts), reverse=True)
print(f"[INFO] Ad-hoc signing all {len(machos)} Mach-O files inside {app_dir.name}...")
for m in machos:
    tmp = m.with_name(m.name + ".fresh_sign_tmp")
    shutil.copyfile(m, tmp)
    shutil.copymode(m, tmp)
    os.replace(tmp, m)
    subprocess.run(["codesign", "--remove-signature", str(m)], check=False, stderr=subprocess.DEVNULL)
    subprocess.run(["codesign", "--force", "--sign", "-", str(m)], check=True)
PY

if [ -d "${APP_DIR}/Contents/Frameworks/Python.framework" ]; then
  codesign --force --sign - "${APP_DIR}/Contents/Frameworks/Python.framework" || true
fi
for subapp in "${APP_DIR}/Contents/Applications/"*.app; do
  [ -d "${subapp}" ] && codesign --force --sign - "${subapp}"
done
codesign --force --sign - "${APP_DIR}"
codesign --verify --deep --strict --verbose=2 "${APP_DIR}"

TARGET_APP="${APP_DIR}"
if [ "${DO_INSTALL}" -eq 1 ]; then
  echo "=== [5/6] Installing to /Applications/Lixteen-EDA.app (Fresh Non-Cloned Tar Copy) ==="
  if pgrep -f "/Applications/Lixteen-EDA.app/Contents/MacOS/kicad" >/dev/null 2>&1; then
    echo "[INFO] Closing running /Applications/Lixteen-EDA.app before replacing bundle..."
    pkill -f "/Applications/Lixteen-EDA.app/Contents/MacOS/kicad" 2>/dev/null || true
    sleep 1
  fi
  rm -rf "/Applications/Lixteen-EDA.app"
  tar -C "${INSTALL_DIR}" -cf - "Lixteen-EDA.app" | tar -C "/Applications" -xf -
  xattr -dr com.apple.quarantine "/Applications/Lixteen-EDA.app" 2>/dev/null || true
  for bin in /Applications/Lixteen-EDA.app/Contents/MacOS/*; do
    if [ -f "${bin}" ] && [ ! -L "${bin}" ]; then
      codesign --remove-signature "${bin}" 2>/dev/null || true
      codesign --force --sign - "${bin}"
    fi
  done
  codesign --force --sign - "/Applications/Lixteen-EDA.app"
  TARGET_APP="/Applications/Lixteen-EDA.app"
else
  echo "=== [5/6] Skipping /Applications Install (--no-install) ==="
fi

echo "=== [6/6] Smoke Testing & Optional DMG Packaging ==="
"${TARGET_APP}/Contents/MacOS/kicad-cli" --version
if [ -x "${TARGET_APP}/Contents/MacOS/lixteen-mcp-server" ]; then
  codesign --verify --verbose=2 "${TARGET_APP}/Contents/MacOS/lixteen-mcp-server"
  LIXTEEN_CRED_FILE=/tmp/lixteen_local_smoke_cred.json "${TARGET_APP}/Contents/MacOS/lixteen-mcp-server" --self-test
fi

DMG_OUT="${DIST_DIR}/ViaLeap-v${APP_VERSION}-macOS-arm64.dmg"
if [ "${DO_DMG}" -eq 1 ]; then
  mkdir -p "${DIST_DIR}"
  rm -rf "${DMG_STAGE}" "${DMG_OUT}" "${DMG_OUT}.sha256"
  mkdir -p "${DMG_STAGE}"
  ditto "${TARGET_APP}" "${DMG_STAGE}/Lixteen-EDA.app"
  ln -s /Applications "${DMG_STAGE}/Applications"
  hdiutil create -volname "ViaLeap ${APP_VERSION}" -srcfolder "${DMG_STAGE}" -ov -format UDZO "${DMG_OUT}"
  shasum -a 256 "${DMG_OUT}" > "${DMG_OUT}.sha256"
  rm -rf "${DMG_STAGE}"
else
  echo "[INFO] Skipping DMG compression (run without --fast / --no-dmg to package .dmg)."
fi

echo ""
echo "================================================================"
echo "[DONE] App bundle: ${TARGET_APP}"
if [ "${DO_DMG}" -eq 1 ]; then
  echo "[DONE] DMG built:  ${DMG_OUT}"
fi
echo "Run: open \"${TARGET_APP}\""
echo "================================================================"
