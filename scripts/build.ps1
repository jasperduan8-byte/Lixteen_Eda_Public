<#
.SYNOPSIS
    Configures and builds Lixteen EDA (Standalone core or full KiCad 10.0.6 + Lixteen C++ engine).
#>
[CmdletBinding()]
param(
    [ValidateSet('Standalone', 'ConfigureOnly', 'Full')]
    [string]$Mode = 'Full',

    [ValidateSet('Release', 'RelWithDebInfo', 'Debug')]
    [string]$BuildType = 'Release',

    [string]$Target = ''
)

$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$toolchainRoot = Join-Path $repoRoot '.local\toolchain'
$vcpkgRoot = Join-Path $toolchainRoot 'vcpkg'

$sysProxyUri = [System.Net.WebRequest]::GetSystemWebProxy().GetProxy([uri]'https://github.com')
if ($sysProxyUri -and $sysProxyUri.Authority -ne 'github.com') {
    $proxyUrl = "http://$($sysProxyUri.Authority)"
    $env:HTTP_PROXY = $proxyUrl
    $env:HTTPS_PROXY = $proxyUrl
    Write-Host "[NET] Using Windows system proxy: $proxyUrl"
}

function Find-VsDevShell {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $vs = & $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vs) {
            $devShell = Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1'
            if (Test-Path -LiteralPath $devShell) { return $devShell }
        }
    }
    foreach ($base in @($env:ProgramFiles, ${env:ProgramFiles(x86)})) {
        foreach ($ed in @('Community', 'Professional', 'Enterprise', 'BuildTools')) {
            $p = Join-Path $base "Microsoft Visual Studio\2022\$ed\Common7\Tools\Launch-VsDevShell.ps1"
            if (Test-Path -LiteralPath $p) { return $p }
        }
    }
    throw 'Visual Studio 2022 C++ workload not found.'
}

$vsDevShell = Find-VsDevShell
& $vsDevShell -Arch amd64 -SkipAutomaticLocation | Out-Null

$swigDir = Join-Path $toolchainRoot 'swigwin-4.3.1'
$gettextBin = Join-Path $toolchainRoot 'gettext0.21-iconv1.16-static-64\bin'
if (Test-Path -LiteralPath $swigDir) {
    $env:Path = "$swigDir;$env:Path"
}
if (Test-Path -LiteralPath $gettextBin) {
    $env:Path = "$gettextBin;$env:Path"
}

if ($Mode -eq 'Standalone') {
    $srcDir = Join-Path $repoRoot 'src\lixteen'
    $buildDir = Join-Path $repoRoot '.local\build\lixteen-standalone'

    Write-Host "=== Configuring Lixteen C++20 Core (Standalone: $BuildType) ==="
    & cmake -G Ninja -S $srcDir -B $buildDir "-DCMAKE_BUILD_TYPE=$BuildType"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host '=== Building Lixteen C++20 Core ==='
    $buildArgs = @('--build', $buildDir)
    if ($Target -ne '') {
        $buildArgs += @('--target', $Target)
    }
    & cmake @buildArgs
    exit $LASTEXITCODE
}

if (-not (Test-Path -LiteralPath (Join-Path $vcpkgRoot 'scripts\buildsystems\vcpkg.cmake'))) {
    throw "vcpkg toolchain not initialized at $vcpkgRoot. Run scripts\bootstrap.ps1 first."
}
if (-not (Test-Path -LiteralPath (Join-Path $swigDir 'swig.exe'))) {
    throw "swig.exe not found under $swigDir. Run scripts\bootstrap.ps1 first."
}
if (-not (Test-Path -LiteralPath (Join-Path $gettextBin 'msgfmt.exe'))) {
    throw "msgfmt.exe not found under $gettextBin. Run scripts\bootstrap.ps1 first."
}

$env:VCPKG_ROOT = $vcpkgRoot
$env:VCPKG_DOWNLOADS = Join-Path $repoRoot '.local\vcpkg-downloads'
$env:VCPKG_DEFAULT_BINARY_CACHE = Join-Path $repoRoot '.local\vcpkg-bincache'
$env:X_VCPKG_REGISTRIES_CACHE = Join-Path $repoRoot '.local\vcpkg-registries'
$env:VCPKG_DISABLE_METRICS = '1'
New-Item -ItemType Directory -Force -Path $env:VCPKG_DOWNLOADS, $env:VCPKG_DEFAULT_BINARY_CACHE, $env:X_VCPKG_REGISTRIES_CACHE | Out-Null

$kicadSrc = Join-Path $repoRoot 'engine\kicad'
$buildDir = Join-Path $repoRoot ".local\build\x64-$BuildType"
$installDir = Join-Path $repoRoot ".local\install\x64-$BuildType"
$vcpkgToolchain = Join-Path $vcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
$overlayPorts = (Join-Path $repoRoot 'cmake\vcpkg-overlays') -replace '\\', '/'
$ninjaExe = ((Get-Command ninja.exe).Source) -replace '\\', '/'

$versionFilePath = Join-Path $repoRoot 'VERSION'
$lixteenVer = '1.0.0'
if (Test-Path -LiteralPath $versionFilePath) {
    $verRaw = (Get-Content -LiteralPath $versionFilePath -Raw).Trim()
    if ($verRaw -match '^\d+\.\d+\.\d+$') {
        $lixteenVer = $verRaw
    }
}

Write-Host "=== Configuring KiCad 10.0.6 + Lixteen EDA ($BuildType, version $lixteenVer) ==="
$cmakeArgs = @(
    '-G', 'Ninja',
    '-S', $kicadSrc,
    '-B', $buildDir,
    '-Wno-dev',
    "-DCMAKE_BUILD_TYPE=$BuildType",
    "-DCMAKE_TOOLCHAIN_FILE=$vcpkgToolchain",
    "-DVCPKG_OVERLAY_PORTS=$overlayPorts",
    "-DCMAKE_MAKE_PROGRAM=$ninjaExe",
    "-DCMAKE_INSTALL_PREFIX=$installDir",
    "-DSWIG_EXECUTABLE=$(Join-Path $swigDir 'swig.exe')",
    "-DKICAD_VERSION_EXTRA=Lixteen-$lixteenVer",
    '-DKICAD_BUILD_QA_TESTS=OFF',
    '-DKICAD_INSTALL_DEMOS=OFF',
    '-DKICAD_SCRIPTING_WXPYTHON=OFF',
    '-DKICAD_USE_SENTRY=OFF',
    '-DKICAD_UPDATE_CHECK=OFF',
    '-DKICAD_WIN32_DPI_AWARE=ON',
    '-DKICAD_BUILD_I18N=ON'
)

& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Mode -eq 'ConfigureOnly') {
    Write-Host "[OK] CMake configuration complete at $buildDir"
    exit 0
}

Write-Host "=== Building KiCad 10.0.6 + Lixteen EDA ($BuildType) ==="
$buildArgs = @('--build', $buildDir)
if ($Target -ne '') {
    $buildArgs += @('--target', $Target)
}
& cmake @buildArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$internalDlls = @(
    (Join-Path $buildDir 'common\kicommon.dll'),
    (Join-Path $buildDir 'common\gal\kigal.dll'),
    (Join-Path $buildDir '3d-viewer\3d_cache\sg\kicad_3dsg.dll')
) | Where-Object { Test-Path -LiteralPath $_ }

$appSubdirs = @(
    (Join-Path $buildDir 'kicad'),
    (Join-Path $buildDir 'eeschema'),
    (Join-Path $buildDir 'pcbnew')
) | Where-Object { Test-Path -LiteralPath $_ }

foreach ($dll in $internalDlls) {
    foreach ($destDir in $appSubdirs) {
        Copy-Item -LiteralPath $dll -Destination $destDir -Force
    }
}

$repoFontsDir = Join-Path $repoRoot 'assets\fonts'
if (Test-Path -LiteralPath $repoFontsDir) {
    $buildFontsDir = Join-Path $buildDir 'share\kicad\fonts'
    New-Item -ItemType Directory -Force -Path $buildFontsDir | Out-Null
    Copy-Item -Path (Join-Path $repoFontsDir '*') -Destination $buildFontsDir -Force
}

$repoHelpDir = Join-Path $repoRoot 'assets\help'
if (Test-Path -LiteralPath $repoHelpDir) {
    $buildHelpDir = Join-Path $buildDir 'kicad\assets\help'
    New-Item -ItemType Directory -Force -Path $buildHelpDir | Out-Null
    Copy-Item -Path (Join-Path $repoHelpDir '*') -Destination $buildHelpDir -Recurse -Force
}
exit 0
