# Install-XERBuildEnv.ps1 - one-command build environment installer for XER.
#
# Sets up everything needed to build the project on a fresh Windows
# machine with the clang-cl toolchain:
#
#   1. Git + Python (winget) and pip cmake/ninja
#   2. llvm-project 21.1.0 release   -> third_party/llvm-project
#   3. xwin MSVC CRT/SDK sysroot     -> third_party/winsdk
#   4. xersync dependency prefix     -> third_party/.xersync-build/prefix
#      (imported from xersync-prefix.tar.gz when present, otherwise
#       built from scratch with xer_sync_dev - that takes hours)
#   5. cmake configure + build (windows-clangcl preset)
#
# Every step is idempotent: artifacts already in place are skipped, so
# re-running the script after a failure resumes where it stopped.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File Install-XERBuildEnv.ps1
#   powershell -ExecutionPolicy Bypass -File Install-XERBuildEnv.ps1 -SkipBuild
#   powershell -ExecutionPolicy Bypass -File Install-XERBuildEnv.ps1 -PrefixArchive D:\xfer\xersync-prefix.tar.gz
#
[CmdletBinding()]
param(
    # Path to a prebuilt dependency prefix archive exported from a
    # machine that already built XER. Default: xersync-prefix.tar.gz
    # next to this script or in the repo root.
    [string]$PrefixArchive = "",

    # Skip the final configure+build (environment only).
    [switch]$SkipBuild,

    # Skip the dependency prefix step entirely (advanced: you will
    # build deps yourself with xer_sync_dev).
    [switch]$SkipDeps,

    # llvm-project release version to fetch.
    [string]$LlvmVersion = "21.1.0"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = $PSScriptRoot
if (-not (Test-Path (Join-Path $RepoRoot "CMakeLists.txt"))) {
    Write-Error "Install-XERBuildEnv.ps1 must live in the XER repo root (CMakeLists.txt not found)"
}

function Step([string]$Message) {
    Write-Host "`n=== $Message" -ForegroundColor Cyan
}

function Have-Command([string]$Name) {
    return $null -ne (Get-Command $Name -ErrorAction SilentlyContinue)
}

function Winget-Install([string]$Id, [string]$What) {
    if (-not (Have-Command "winget")) {
        Write-Error "$What is missing and winget is unavailable - install $What manually, then re-run."
    }
    Write-Host "[install] $What via winget ($Id)"
    & winget install --id $Id --exact --silent --accept-source-agreements --accept-package-agreements
    if ($LASTEXITCODE -ne 0) { Write-Error "winget failed installing $Id" }
    # winget installs do not refresh this process's PATH.
    $env:Path = [System.Environment]::GetEnvironmentVariable("Path", "Machine") + ";" +
                [System.Environment]::GetEnvironmentVariable("Path", "User")
}

# -- 1. Git --------------------------------------------------------
Step "Git"
if (Have-Command "git") {
    Write-Host "[ok] git found: $((git --version) -join '')"
} else {
    Winget-Install "Git.Git" "Git"
    if (-not (Have-Command "git")) { Write-Error "git still not on PATH - open a new shell and re-run" }
}

# -- 2. Python + pip cmake/ninja -----------------------------------
Step "Python, cmake, ninja"
$python = $null
foreach ($candidate in @("python", "py")) {
    if (Have-Command $candidate) { $python = $candidate; break }
}
if (-not $python) {
    Winget-Install "Python.Python.3.13" "Python 3.13"
    $python = "python"
    if (-not (Have-Command "python")) {
        $python = "py"
    }
}
Write-Host "[ok] python: $((& $python --version) -join '')"

# cmake/ninja come as pip wheels - same layout the reference build
# machine uses (Scripts\cmake.exe / ninja.exe inside the Python root).
$needPip = $false
foreach ($tool in @("cmake", "ninja")) {
    $onPath = Have-Command $tool
    if (-not $onPath) {
        # pip-installed console scripts do not always land on PATH -
        # probe the user/base Scripts dirs before deciding.
        $probe = & $python -c "import sysconfig, os; print(os.path.join(sysconfig.get_path('scripts'), '$tool.exe'))" 2>$null
        if ($probe -and (Test-Path $probe)) {
            Write-Host "[ok] $tool already at $probe"
        } else {
            $needPip = $true
        }
    } else {
        Write-Host "[ok] $tool on PATH"
    }
}
if ($needPip) {
    Write-Host "[install] pip install cmake ninja"
    & $python -m pip install --upgrade pip
    & $python -m pip install cmake ninja
    if ($LASTEXITCODE -ne 0) { Write-Error "pip install cmake ninja failed" }
}

function Resolve-Tool([string]$Name) {
    if (Have-Command $Name) { return (Get-Command $Name).Source }
    $probe = & $python -c "import sysconfig, os; print(os.path.join(sysconfig.get_path('scripts'), '$Name.exe'))" 2>$null
    if ($probe -and (Test-Path $probe)) { return $probe }
    Write-Error "$Name not found even after pip install"
}
$cmake = Resolve-Tool "cmake"
$ninja = Resolve-Tool "ninja"
Write-Host "[ok] cmake: $cmake"
Write-Host "[ok] ninja: $ninja"

# -- 3. llvm-project toolchain -------------------------------------
Step "llvm-project toolchain (clang-cl $LlvmVersion)"
$llvmRoot = Join-Path $RepoRoot "third_party\llvm-project"
if (Test-Path (Join-Path $llvmRoot "bin\clang-cl.exe")) {
    Write-Host "[ok] clang-cl already present"
} else {
    $asset = "clang+llvm-$LlvmVersion-x86_64-pc-windows-msvc.tar.xz"
    $url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LlvmVersion/$asset"
    $dl = Join-Path $env:TEMP $asset
    if (-not (Test-Path $dl)) {
        Write-Host "[download] $url"
        Invoke-WebRequest -Uri $url -OutFile $dl -UseBasicParsing
    }
    Write-Host "[extract] $asset -> third_party"
    New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "third_party") | Out-Null
    # The tarball contains a top-level clang+llvm-<ver>-... directory -
    # extract into a staging dir and rename so bin/clang-cl.exe lands
    # exactly at third_party/llvm-project/bin/clang-cl.exe.
    $stage = Join-Path $env:TEMP "xer-llvm-stage"
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force -Path $stage | Out-Null
    & "$env:SystemRoot\System32\tar.exe" -xzf $dl -C $stage
    if ($LASTEXITCODE -ne 0) { Write-Error "tar extraction failed for $asset" }
    $inner = Get-ChildItem $stage -Directory | Select-Object -First 1
    if (Test-Path $llvmRoot) { Remove-Item -Recurse -Force $llvmRoot }
    Move-Item $inner.FullName $llvmRoot
    Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
    if (-not (Test-Path (Join-Path $llvmRoot "bin\clang-cl.exe"))) {
        Write-Error "clang-cl.exe not found after extraction - the llvm release layout may have changed"
    }
    Write-Host "[ok] clang-cl installed"
}

# -- 4. xwin MSVC CRT/SDK sysroot ----------------------------------
Step "MSVC CRT/SDK sysroot (xwin)"
$winsdk = Join-Path $RepoRoot "third_party\winsdk"
if (Test-Path (Join-Path $winsdk "VC\Tools\MSVC")) {
    Write-Host "[ok] winsdk sysroot already present"
} else {
    # xwin ships prebuilt binaries (tar.gz) - no Rust toolchain required.
    $xwinVer = "0.6.5"
    $xwinTgz = Join-Path $env:TEMP "xwin-$xwinVer-x86_64-pc-windows-msvc.tar.gz"
    $xwinDir = Join-Path $env:TEMP "xwin-$xwinVer"
    $xwinExe = Join-Path $xwinDir "xwin-$xwinVer-x86_64-pc-windows-msvc\xwin.exe"
    if (-not (Test-Path $xwinExe)) {
        if (-not (Test-Path $xwinTgz)) {
            $xwinUrl = "https://github.com/Jake-Shadle/xwin/releases/download/$xwinVer/xwin-$xwinVer-x86_64-pc-windows-msvc.tar.gz"
            Write-Host "[download] $xwinUrl"
            Invoke-WebRequest -Uri $xwinUrl -OutFile $xwinTgz -UseBasicParsing
        }
        New-Item -ItemType Directory -Force -Path $xwinDir | Out-Null
        & "$env:SystemRoot\System32\tar.exe" -xzf $xwinTgz -C $xwinDir
        if ($LASTEXITCODE -ne 0) { Write-Error "xwin archive extraction failed" }
    }
    if (-not (Test-Path $xwinExe)) { Write-Error "xwin.exe not found after extraction" }
    Write-Host "[xwin] splatting CRT/SDK (downloads ~2GB from Microsoft) - patience"
    & $xwinExe --accept-license --sdk-version 10.0.22621 splat --use-winsysroot-style --preserve-ms-arch-notation --output $winsdk
    if ($LASTEXITCODE -ne 0) { Write-Error "xwin splat failed" }
    if (-not (Test-Path (Join-Path $winsdk "VC\Tools\MSVC"))) {
        Write-Error "winsdk layout missing after splat"
    }
    Write-Host "[ok] winsdk sysroot ready"
}

# -- 5. Dependency prefix ------------------------------------------
Step "xersync dependency prefix"
$prefixDir = Join-Path $RepoRoot "third_party\.xersync-build\prefix"
if (Test-Path (Join-Path $prefixDir "lib")) {
    Write-Host "[ok] prefix already present"
} elseif ($SkipDeps) {
    Write-Host "[skip] -SkipDeps given"
} else {
    if ($PrefixArchive -eq "") {
        foreach ($candidate in @(
            (Join-Path $PSScriptRoot "xersync-prefix.tar.gz"),
            (Join-Path $RepoRoot "xersync-prefix.tar.gz"))) {
            if (Test-Path $candidate) { $PrefixArchive = $candidate; break }
        }
    }
    if ($PrefixArchive -ne "" -and (Test-Path $PrefixArchive)) {
        Write-Host "[import] $PrefixArchive"
        $stageRoot = Join-Path $RepoRoot "third_party\.xersync-build"
        New-Item -ItemType Directory -Force -Path $stageRoot | Out-Null
        & "$env:SystemRoot\System32\tar.exe" -xzf $PrefixArchive -C $stageRoot
        if ($LASTEXITCODE -ne 0) { Write-Error "prefix archive extraction failed" }

        # The archive was packed on another machine: cmake config and
        # pkgconfig files inside carry the ORIGINAL absolute prefix.
        # Rewrite every textual reference to this machine's layout.
        Write-Host "[fixup] rewriting absolute paths inside prefix configs"
        $newPrefix = $prefixDir -replace '\\', '/'
        $needles = @(
            "C:/Users/Administrator/repos/XER/third_party/.xersync-build/prefix",
            "C:\Users\Administrator\repos\XER\third_party\.xersync-build\prefix"
        )
        $files = Get-ChildItem $prefixDir -Recurse -Include *.cmake, *.pc -File -ErrorAction SilentlyContinue
        $fixed = 0
        foreach ($f in $files) {
            $text = [System.IO.File]::ReadAllText($f.FullName)
            $orig = $text
            foreach ($n in $needles) { $text = $text.Replace($n, $newPrefix) }
            if ($text -ne $orig) {
                [System.IO.File]::WriteAllText($f.FullName, $text)
                $fixed++
            }
        }
        Write-Host "[ok] prefix imported ($fixed config files path-fixed)"
    } else {
        Write-Host ("[manual] no prebuilt prefix archive found next to the script.`n" +
            "`n" +
            "  Fast path: copy xersync-prefix.tar.gz from a machine that already`n" +
            "  builds XER (it is produced in ~/xer_transfer there) next to this`n" +
            "  script and re-run -- dependency build time drops from hours to minutes.`n" +
            "`n" +
            "  Slow path: build everything from source with xer_sync_dev:`n" +
            "    powershell -ExecutionPolicy Bypass -File BootstrapXERSyncDev.ps1`n" +
            "    .\xer_sync_dev.exe sync third_party\3RD.xersyunc`n" +
            "    .\xer_sync_dev.exe cmake-gen third_party\3RD.xersyunc`n" +
            "    .\xer_sync_dev.exe --cmake-build-all third_party\3RD.xersyunc`n" +
            "  then re-run this installer.")
        Write-Error "dependency prefix missing - see the instructions above"
    }
}

# -- 6. Configure + build ------------------------------------------
if (-not $SkipBuild) {
    Step "cmake configure (windows-clangcl)"
    & $cmake --preset windows-clangcl
    if ($LASTEXITCODE -ne 0) { Write-Error "cmake configure failed - see output above" }

    Step "cmake build (windows-clangcl)"
    & $cmake --build --preset windows-clangcl
    if ($LASTEXITCODE -ne 0) { Write-Error "cmake build failed - see output above" }

    Step "done"
    Write-Host "Build complete - binaries in out\build\windows-clangcl\bin" -ForegroundColor Green
} else {
    Write-Host "`nEnvironment ready - build later with:" -ForegroundColor Green
    Write-Host "  cmake --preset windows-clangcl"
    Write-Host "  cmake --build --preset windows-clangcl"
}
