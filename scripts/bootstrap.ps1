<#
.SYNOPSIS
    Bootstraps the Windows x64 C++20 / KiCad 10.0.6 build toolchain under .local/toolchain/.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$toolchainRoot = Join-Path $repoRoot '.local\toolchain'
$downloadsRoot = Join-Path $toolchainRoot 'downloads'
$vcpkgDownloads = Join-Path $repoRoot '.local\vcpkg-downloads'
$vcpkgBinCache = Join-Path $repoRoot '.local\vcpkg-bincache'

New-Item -ItemType Directory -Force -Path $toolchainRoot, $downloadsRoot, $vcpkgDownloads, $vcpkgBinCache | Out-Null

# Propagate active Windows system web proxy to git and vcpkg subprocesses when configured.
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

function Assert-CommandAvailable([string]$Name) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if (-not $cmd) {
        throw "Required build tool '$Name' was not found on PATH."
    }
    return $cmd.Source
}

function Invoke-VerifiedZipTool {
    param(
        [string]$Name,
        [string]$Url,
        [string]$ExpectedSha256,
        [string]$ZipPath,
        [string]$ExtractDir,
        [string]$ExpectedExeRelativePath
    )

    $expectedExe = Join-Path $ExtractDir $ExpectedExeRelativePath
    if (Test-Path -LiteralPath $expectedExe) {
        Write-Host "[OK] $Name already present at $expectedExe"
        return $expectedExe
    }

    if (-not (Test-Path -LiteralPath $ZipPath)) {
        Write-Host "[DL] Downloading $Name from $Url ..."
        Invoke-WebRequest -Uri $Url -OutFile $ZipPath -UserAgent 'NativeHost' -MaximumRedirection 8 -TimeoutSec 180 -UseBasicParsing
    }

    $actualHash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash.ToUpperInvariant()
    if ($actualHash -ne $ExpectedSha256.ToUpperInvariant()) {
        Remove-Item -Path $ZipPath -Force -ErrorAction SilentlyContinue
        throw "$Name SHA-256 mismatch: expected $ExpectedSha256, got $actualHash"
    }

    Write-Host "[OK] Verified $Name SHA-256 ($actualHash)"
    New-Item -ItemType Directory -Force -Path $ExtractDir | Out-Null
    Expand-Archive -Path $ZipPath -DestinationPath $ExtractDir -Force

    if (-not (Test-Path -LiteralPath $expectedExe)) {
        throw "$Name extracted to $ExtractDir, but $expectedExe was not found."
    }
    return $expectedExe
}

Write-Host '=== 1. Checking Visual Studio 2022 MSVC x64 DevShell ==='
$vsDevShell = Find-VsDevShell
& $vsDevShell -Arch amd64 -SkipAutomaticLocation | Out-Null

$clPath = Assert-CommandAvailable 'cl.exe'
$rcPath = Assert-CommandAvailable 'rc.exe'
$cmakePath = Assert-CommandAvailable 'cmake.exe'
$ninjaPath = Assert-CommandAvailable 'ninja.exe'
$gitPath = Assert-CommandAvailable 'git.exe'

Write-Host "[OK] cl.exe:    $clPath"
Write-Host "[OK] rc.exe:    $rcPath"
Write-Host "[OK] cmake.exe: $cmakePath"
Write-Host "[OK] ninja.exe: $ninjaPath"
Write-Host "[OK] git.exe:   $gitPath"

Write-Host '=== 2. Preparing SWIG and gettext tools ==='
$swigExe = Invoke-VerifiedZipTool `
    -Name 'swigwin-4.3.1' `
    -Url 'https://sourceforge.net/projects/swig/files/swigwin/swigwin-4.3.1/swigwin-4.3.1.zip/download?use_mirror=pilotfiber' `
    -ExpectedSha256 '7EA5197C557AF20B2F7780FFCFE803BBE0E2009F5846874112AEA37E5F693417' `
    -ZipPath (Join-Path $downloadsRoot 'swigwin-4.3.1.zip') `
    -ExtractDir $toolchainRoot `
    -ExpectedExeRelativePath 'swigwin-4.3.1\swig.exe'

$gettextDir = Join-Path $toolchainRoot 'gettext0.21-iconv1.16-static-64'
$msgfmtExe = Invoke-VerifiedZipTool `
    -Name 'gettext-0.21-static-64' `
    -Url 'https://github.com/mlocati/gettext-iconv-windows/releases/download/v0.21-v1.16/gettext0.21-iconv1.16-static-64.zip' `
    -ExpectedSha256 '721395C2E057EEED321F0C793311732E57CB4FA30D5708672A13902A69A77D43' `
    -ZipPath (Join-Path $downloadsRoot 'gettext0.21-iconv1.16-static-64.zip') `
    -ExtractDir $gettextDir `
    -ExpectedExeRelativePath 'bin\msgfmt.exe'

Write-Host '=== 3. Preparing vcpkg at .local/toolchain/vcpkg ==='
$vcpkgCommit = '66c0373dc7fca549e5803087b9487edfe3aca0a1'
$vcpkgRoot = Join-Path $toolchainRoot 'vcpkg'

if (-not (Test-Path -LiteralPath (Join-Path $vcpkgRoot '.git'))) {
    if (Test-Path -LiteralPath $vcpkgRoot) {
        Remove-Item -Recurse -Force $vcpkgRoot
    }
    Write-Host "[GIT] Initializing shallow vcpkg repo at $vcpkgRoot ..."
    & git init $vcpkgRoot
    if ($LASTEXITCODE -ne 0) {
        throw 'Failed to initialize vcpkg repository.'
    }
    Push-Location $vcpkgRoot
    try {
        & git remote add origin https://github.com/microsoft/vcpkg.git
        if ($LASTEXITCODE -ne 0) {
            throw 'Failed to add vcpkg origin remote.'
        }
    } finally {
        Pop-Location
    }
}

Push-Location $vcpkgRoot
try {
    & git fetch origin $vcpkgCommit --depth 1
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to fetch vcpkg commit $vcpkgCommit"
    }
    & git checkout --detach FETCH_HEAD
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to checkout vcpkg commit $vcpkgCommit"
    }

    $vcpkgExe = Join-Path $vcpkgRoot 'vcpkg.exe'
    if (-not (Test-Path -LiteralPath $vcpkgExe)) {
        Write-Host '[RUN] Bootstrapping vcpkg.exe ...'
        & cmd.exe /c 'bootstrap-vcpkg.bat -disableMetrics'
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $vcpkgExe)) {
            throw 'vcpkg.exe could not be bootstrapped.'
        }
    }
} finally {
    Pop-Location
}

Write-Host "[DONE] Windows x64 toolchain ready at $toolchainRoot"
