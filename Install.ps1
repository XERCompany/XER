# Install.ps1 — provision the XER build toolchain from scratch.
#
# Everything lands in <repo>/third_party/toolchains/:
#   llvm-project/   clang-cl + lld (official LLVM release archive)
#   xwin/           MSVC CRT + Windows SDK sysroot (xwin splat)
#   ninja/          ninja.exe
#   gn/             gn.exe (Chromium CIPD)
#   posix/          busybox.exe + make.exe (sh/coreutils for autotools builds)
#
# No Visual Studio, no vcpkg, no MSYS2, no admin rights needed.
# Idempotent: existing tools are skipped, re-runs resume after failure.
#
# Usage:  powershell -ExecutionPolicy Bypass -File Install.ps1
#         (optionally -ToolchainRoot <path> to override the target dir)

[CmdletBinding()]
param(
    [string]$ToolchainRoot = ''
)

$ErrorActionPreference = 'Stop'
# $PSScriptRoot is unreliable inside param() defaults — resolve in the body.
if (-not $ToolchainRoot) {
    $ToolchainRoot = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) 'third_party\toolchains'
}
$ProgressPreference    = 'SilentlyContinue'   # IWR is unusably slow otherwise

# Pinned versions — bump deliberately, never float.
$LlvmVersion  = '21.1.0'
$XwinVersion  = '0.6.5'
$PyVersion    = '3.13.17'
$MesonVersion = '1.12.1'
$FauxVcVer    = '14.44.35207'
# CUDA redist component versions (redist manifest for CUDA 13.5)
$CudartVer    = '13.5.76'
$CrtVer       = '13.5.79'
$CcclVer      = '13.3.5.0.6'
$LibNvvmVer   = '13.5.79'
$NinjaVersion = '1.13.2'
$CcacheVersion = '4.12.2'
$MakeZipUrl   = 'https://sourceforge.net/projects/ezwinports/files/make-4.4.1-without-guile-w32-bin.zip/download'
$BusyboxUrl   = 'https://frippery.org/files/busybox/busybox64u.exe'
$GnUrl        = 'https://chrome-infra-packages.appspot.com/dl/gn/gn/windows-amd64/+/latest'
$XwinSdk      = '10.0.22621'
$PwshVersion  = '7.4.22'

$Dl = Join-Path $ToolchainRoot '.downloads'
New-Item -ItemType Directory -Force $Dl | Out-Null

function Get-File($Urls, $Dest) {
    if (Test-Path $Dest) { return }
    $parent = Split-Path -Parent $Dest
    if ($parent) { New-Item -ItemType Directory -Force $parent | Out-Null }
    $tmp = "$Dest.partial"
    # curl.exe (ships with Windows 10+) — unlike Invoke-WebRequest it follows
    # sourceforge-style mirror chains correctly and is ~10x faster.
    foreach ($Url in @($Urls)) {
        Write-Host "download  $Url"
        & "$env:WINDIR\System32\curl.exe" -fL --retry 3 --connect-timeout 15 -o $tmp $Url
        if (-not $LASTEXITCODE -and (Test-Path $tmp)) {
            Move-Item -Force $tmp $Dest
            return
        }
        Remove-Item -Force $tmp -ErrorAction SilentlyContinue
        Write-Warning "download failed: $Url"
    }
    throw "download failed (all mirrors): $(@($Urls) -join ', ')"
}

function Expand-Tar($Archive, $Dest) {
    # bsdtar ships with Windows 10+ — handles zip/tar.gz/tar.xz uniformly.
    New-Item -ItemType Directory -Force $Dest | Out-Null
    & "$env:WINDIR\System32\tar.exe" -xf $Archive -C $Dest
    if ($LASTEXITCODE) { throw "tar extract failed: $Archive" }
}

function Expand-ZipFile($Archive, $Dest) {
    New-Item -ItemType Directory -Force $Dest | Out-Null
    Expand-Archive -Force -Path $Archive -DestinationPath $Dest
}

# ---------------------------------------------------------------- llvm ----
$llvmDir = Join-Path $ToolchainRoot 'llvm-project'
if (-not (Test-Path "$llvmDir\bin\clang-cl.exe")) {
    Write-Host '=== llvm-project ==='
    $tgz = Join-Path $Dl "clang+llvm-$LlvmVersion-x86_64-pc-windows-msvc.tar.xz"
    Get-File "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LlvmVersion/clang+llvm-$LlvmVersion-x86_64-pc-windows-msvc.tar.xz" $tgz
    $stage = Join-Path $Dl 'llvm-stage'
    Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
    Expand-Tar $tgz $stage
    # Release archive nests everything under clang+llvm-<ver>-x86_64-pc-windows-msvc/
    $inner = Get-ChildItem $stage -Directory | Select-Object -First 1
    New-Item -ItemType Directory -Force $ToolchainRoot | Out-Null
    Move-Item -Force $inner.FullName $llvmDir
    Remove-Item -Recurse -Force $stage
}
Write-Host "ok        llvm-project  $llvmDir"

# ffmpeg/msvc-style configure scripts probe link.exe/lib.exe by name —
# hardlink lld-link/llvm-lib under the msvc names.
foreach ($pair in @(@('lld-link.exe','link.exe'), @('llvm-lib.exe','lib.exe'))) {
    $dst = Join-Path $llvmDir "bin\$($pair[1])"
    if (-not (Test-Path $dst)) {
        New-Item -ItemType HardLink -Path $dst -Target (Join-Path $llvmDir "bin\$($pair[0])") | Out-Null
    }
}
# ----------------------------------------------------------------- xwin ----
$xwinDir = Join-Path $ToolchainRoot 'xwin'
if (-not (Test-Path "$xwinDir\Windows Kits")) {
    Write-Host '=== xwin (MSVC CRT + Windows SDK sysroot) ==='
    $xwinExe = Join-Path $ToolchainRoot 'xwin.exe'
    if (-not (Test-Path $xwinExe)) {
        $xtgz = Join-Path $Dl "xwin-$XwinVersion-x86_64-pc-windows-msvc.tar.gz"
        Get-File "https://github.com/Jake-Shadle/xwin/releases/download/$XwinVersion/xwin-$XwinVersion-x86_64-pc-windows-msvc.tar.gz" $xtgz
        $xstage = Join-Path $Dl 'xwin-stage'
        Remove-Item -Recurse -Force $xstage -ErrorAction SilentlyContinue
        Expand-Tar $xtgz $xstage
        $xbin = Get-ChildItem -Recurse $xstage -Filter xwin.exe | Select-Object -First 1
        New-Item -ItemType Directory -Force $ToolchainRoot | Out-Null
        Copy-Item $xbin.FullName $xwinExe
        Remove-Item -Recurse -Force $xstage
    }
    # splat downloads the CRT+SDK payloads from Microsoft and unpacks them in
    # winsysroot layout (~2GB); --preserve-ms-arch-notation keeps lib/x64 paths.
    & $xwinExe --accept-license --sdk-version $XwinSdk `
        --cache-dir (Join-Path $Dl "xwin-cache") `
        splat --use-winsysroot-style --preserve-ms-arch-notation `
        --output $xwinDir
    if ($LASTEXITCODE) { throw "xwin splat failed" }
}
Write-Host "ok        xwin          $xwinDir"

# ---------------------------------------------------- vs compat junctions ---
# OpenSSL/skia/v8 build scripts expect the classic VS layout
# (VC/Tools/MSVC/<ver> and Windows Kits/<ver>) — junction views over the
# xwin sysroot provide it without duplicating gigabytes of CRT/SDK payloads.
$msvcrtDir  = Join-Path $ToolchainRoot 'msvcrt'
$win10sdkDir = Join-Path $ToolchainRoot 'win10sdk'
if (-not (Test-Path (Join-Path $msvcrtDir 'include'))) {
    $vcSrc = Get-ChildItem (Join-Path $xwinDir 'VC/Tools/MSVC') -Directory |
        Sort-Object Name -Descending | Select-Object -First 1
    if (-not $vcSrc) { throw "xwin MSVC dir missing under $xwinDir" }
    New-Item -ItemType Junction -Path $msvcrtDir -Target $vcSrc.FullName | Out-Null
}
if (-not (Test-Path (Join-Path $win10sdkDir 'Include'))) {
    New-Item -ItemType Junction -Path $win10sdkDir -Target (Join-Path $xwinDir 'Windows Kits/10') | Out-Null
}
# skia's gn toolchain wants <vs>/VC/Tools/MSVC/<vc_ver> and
# <root>/Windows Kits/10 — the faux views satisfy those lookups; the dir
# name under MSVC/ is the token passed as gn's win_toolchain_version.
$fauxVcDir = Join-Path $ToolchainRoot "fauxvs/VC/Tools/MSVC/$FauxVcVer"
if (-not (Test-Path (Join-Path $fauxVcDir 'include'))) {
    New-Item -ItemType Directory -Force $fauxVcDir | Out-Null
    New-Item -ItemType Junction -Path (Join-Path $fauxVcDir 'include') -Target (Join-Path $msvcrtDir 'include') | Out-Null
    New-Item -ItemType Junction -Path (Join-Path $fauxVcDir 'lib') -Target (Join-Path $msvcrtDir 'lib') | Out-Null
}
$fauxSdkDir = Join-Path $ToolchainRoot 'fauxsdk'
$fauxKits = Join-Path $fauxSdkDir 'Windows Kits'
if (-not (Test-Path (Join-Path $fauxKits '10'))) {
    if (Test-Path $fauxKits) { (Get-Item $fauxKits).Delete() }
    New-Item -ItemType Directory -Force $fauxSdkDir | Out-Null
    New-Item -ItemType Junction -Path $fauxKits -Target (Join-Path $xwinDir 'Windows Kits') | Out-Null
}
Write-Host "ok        vs-junctions  msvcrt win10sdk fauxvs fauxsdk"

# -------------------------------------------------------------- gbash -------
# autoconf EPs need real GNU sed/gawk (busybox's are too weak); git-for-windows
# ships them under usr/bin — junction the install instead of copying ~300MB.
$gbashDir = Join-Path $ToolchainRoot 'gbash'
if (-not (Test-Path (Join-Path $gbashDir 'usr/bin/sed.exe'))) {
    $gitRoot = Join-Path $env:ProgramFiles 'Git'
    if (Test-Path (Join-Path $gitRoot 'usr/bin/sed.exe')) {
        New-Item -ItemType Junction -Path $gbashDir -Target $gitRoot | Out-Null
    } else {
        Write-Warning 'Git for Windows not found — autoconf deps need usr/bin/sed.exe + gawk.exe'
    }
}
Write-Host "ok        gbash         $gbashDir"

# ---------------------------------------------------------------- ninja ----
$ninjaDir = Join-Path $ToolchainRoot 'ninja'
if (-not (Test-Path "$ninjaDir\ninja.exe")) {
    Write-Host '=== ninja ==='
    $zip = Join-Path $Dl 'ninja-win.zip'
    Get-File "https://github.com/ninja-build/ninja/releases/download/v$NinjaVersion/ninja-win.zip" $zip
    Expand-ZipFile $zip $ninjaDir
}
Write-Host "ok        ninja         $ninjaDir"

# -------------------------------------------------------------------- gn ---
$gnDir = Join-Path $ToolchainRoot 'gn'
if (-not (Test-Path "$gnDir\gn.exe")) {
    Write-Host '=== gn ==='
    $zip = Join-Path $Dl 'gn-windows-amd64.zip'
    Get-File $GnUrl $zip
    Expand-ZipFile $zip $gnDir
}
Write-Host "ok        gn            $gnDir"

# ----------------------------------------------------------------- posix ---
# sh + coreutils + make for autotools-driven deps (ffmpeg, icu). busybox
# resolves applets by argv[0], so copy it under each applet name.
$posixDir = Join-Path $ToolchainRoot 'posix'
if (-not (Test-Path "$posixDir\busybox.exe")) {
    Write-Host '=== busybox posix shim ==='
    # frippery.org is the sole upstream and has no CDN — CI runners hit it
    # intermittently, so fall back to the archived byte-identical copy.
    Get-File @($BusyboxUrl,
               'https://web.archive.org/web/20261028135221id_/https://frippery.org/files/busybox/busybox64u.exe') `
          "$posixDir\busybox.exe"
}
$applets = @('sh','bash','sed','awk','grep','egrep','cat','cp','mv','rm','mkdir',
             'rmdir','ln','chmod','touch','echo','printf','test','true','false',
             'tr','sort','uniq','head','tail','wc','diff','cmp','find','xargs',
             'basename','dirname','env','which','uname','sleep','expr','cut',
             'paste','comm','od','dd','install')
foreach ($a in $applets) {
    $link = Join-Path $posixDir "$a.exe"
    if (-not (Test-Path $link)) { Copy-Item "$posixDir\busybox.exe" $link }
}
if (-not (Test-Path "$posixDir\make.exe")) {
    Write-Host '=== GNU make (ezwinports) ==='
    $zip = Join-Path $Dl 'make-ezwinports.zip'
    Get-File $MakeZipUrl $zip
    $mstage = Join-Path $Dl 'make-stage'
    Remove-Item -Recurse -Force $mstage -ErrorAction SilentlyContinue
    Expand-ZipFile $zip $mstage
    Copy-Item "$mstage\bin\make.exe" "$posixDir\make.exe"
    Remove-Item -Recurse -Force $mstage
}
Write-Host "ok        posix         $posixDir"


# ----------------------------------------------------------------- nasm ----
# x265 assembly — real perf win over the C fallbacks.
$nasmDir = Join-Path $ToolchainRoot 'nasm'
if (-not (Test-Path (Join-Path $nasmDir 'nasm.exe'))) {
    Write-Host '=== nasm ==='
    $zip = Join-Path $Dl 'nasm-win64.zip'
    Get-File 'https://www.nasm.us/pub/nasm/releasebuilds/2.16.03/win64/nasm-2.16.03-win64.zip' $zip
    $nstage = Join-Path $Dl 'nasm-stage'
    Remove-Item -Recurse -Force $nstage -ErrorAction SilentlyContinue
    Expand-ZipFile $zip $nstage
    New-Item -ItemType Directory -Force $nasmDir | Out-Null
    Copy-Item (Join-Path $nstage 'nasm-2.16.03\nasm.exe') (Join-Path $nasmDir 'nasm.exe')
    Remove-Item -Recurse -Force $nstage
}
Write-Host "ok        nasm          $nasmDir"


# ---------------------------------------------------------- pkg-config ----
# pkg-config-lite prebuilt — ffmpeg/configure probes resolve prefix libs.
$pkgDir = Join-Path $ToolchainRoot 'pkgconfig'
if (-not (Test-Path (Join-Path $pkgDir 'pkg-config.exe'))) {
    Write-Host '=== pkg-config-lite ==='
    $zip = Join-Path $Dl 'pkg-config-lite.zip'
    Get-File 'https://sourceforge.net/projects/pkgconfiglite/files/0.28-1/pkg-config-lite-0.28-1_bin-win32.zip/download' $zip
    $pstage = Join-Path $Dl 'pkgcfg-stage'
    Remove-Item -Recurse -Force $pstage -ErrorAction SilentlyContinue
    Expand-ZipFile $zip $pstage
    New-Item -ItemType Directory -Force $pkgDir | Out-Null
    Copy-Item (Join-Path (Join-Path $pstage 'pkg-config-lite-0.28-1/bin') 'pkg-config.exe') (Join-Path $pkgDir 'pkg-config.exe')
    Remove-Item -Recurse -Force $pstage
}
Write-Host "ok        pkg-config    $pkgDir"

# ----------------------------------------------------------- powershell ----
# pwsh for depot_tools/cipd bootstrap (v8 fetch) — cipd.bat hardcodes the
# `powershell` binary name, so pwsh.exe is mirrored under powershell.exe.
$psDir = Join-Path $ToolchainRoot 'powershell'
if (-not (Test-Path (Join-Path $psDir 'pwsh.exe'))) {
    Write-Host '=== powershell ==='
    $zip = Join-Path $Dl "PowerShell-$PwshVersion-win-x64.zip"
    Get-File "https://github.com/PowerShell/PowerShell/releases/download/v$PwshVersion/PowerShell-$PwshVersion-win-x64.zip" $zip
    Expand-ZipFile $zip $psDir
}
$psAlias = Join-Path $psDir 'powershell.exe'
if (-not (Test-Path $psAlias)) {
    Copy-Item (Join-Path $psDir 'pwsh.exe') $psAlias
}
Write-Host "ok        powershell    $psDir"

# -------------------------------------------------------- winappsdk ---------
# Windows App SDK redistributable (runtime + tools).
$winappDir = Join-Path $ToolchainRoot 'winappsdk'
if (-not (Test-Path "$winappDir\Tools")) {
    Write-Host '=== Windows App SDK ==='
    $zip = Join-Path $Dl 'Microsoft.WindowsAppRuntime.Redist.2.7.zip'
    Get-File 'https://aka.ms/windowsappsdk/2.7/2.7.2/Microsoft.WindowsAppRuntime.Redist.2.7.zip' $zip
    Expand-ZipFile $zip $winappDir
}
Write-Host "ok        winappsdk     $winappDir"

# ------------------------------------------------------------- perl ---------
# Strawberry Perl portable — OpenSSL's Configure needs a full perl (the
# git-for-windows perl lacks Locale::Maketext::Simple et al).
$perlDir = Join-Path $ToolchainRoot 'perl'
if (-not (Test-Path (Join-Path $perlDir 'perl/bin/perl.exe'))) {
    Write-Host '=== perl ==='
    $zip = Join-Path $Dl 'strawberry-perl-5.42.3.1-64bit-portable.zip'
    Get-File 'https://github.com/StrawberryPerl/Perl-Dist-Strawberry/releases/download/SP_54231_64bit/strawberry-perl-5.42.3.1-64bit-portable.zip' $zip
    Expand-ZipFile $zip $perlDir
}
Write-Host "ok        perl          $perlDir"

# ------------------------------------------------------------- python -------
# CPython (NuGet distro, self-contained under tools/) + meson — the meson
# EPs (pixman/cairo/fontconfig) and the v8 depot scripts need both.
$pyDir = Join-Path $ToolchainRoot 'python'
if (-not (Test-Path (Join-Path $pyDir 'tools/python.exe'))) {
    Write-Host '=== python (nuget) ==='
    $zip = Join-Path $Dl "python-$PyVersion-nuget.zip"
    Get-File "https://api.nuget.org/v3-flatcontainer/python/$PyVersion/python.$PyVersion.nupkg" $zip
    Expand-ZipFile $zip $pyDir
}
Write-Host "ok        python        $pyDir"

$mesonExe = Join-Path $pyDir 'tools/Scripts/meson.exe'
if (-not (Test-Path $mesonExe)) {
    Write-Host '=== meson (pip) ==='
    & (Join-Path $pyDir 'tools/python.exe') -m pip install --disable-pip-version-check -q "meson==$MesonVersion"
    if ($LASTEXITCODE) { throw "pip install meson failed" }
}
Write-Host "ok        meson         $mesonExe"

# ------------------------------------------------------------- rust ---------
# rustup + pinned stable toolchain + cargo-c — rav1e's C-API packaging.
# The target linker is overridden to lld-link in the superbuild, so no MSVC
# installation is ever consulted.
$RustVersion = '1.100.1'
$rustDir = Join-Path $ToolchainRoot 'rust'
$env:CARGO_HOME  = Join-Path $rustDir 'cargo'
$env:RUSTUP_HOME = Join-Path $rustDir 'rustup'
if (-not (Test-Path (Join-Path $rustDir 'cargo/bin/cargo.exe'))) {
    Write-Host '=== rustup ==='
    $rustupExe = Join-Path $Dl 'rustup-init.exe'
    Get-File 'https://static.rust-lang.org/rustup/dist/x86_64-pc-windows-msvc/rustup-init.exe' $rustupExe
    & $rustupExe -y --quiet --profile minimal --default-toolchain "$RustVersion" `
        --default-host x86_64-pc-windows-msvc --target x86_64-pc-windows-msvc --no-modify-path
    if ($LASTEXITCODE) { throw "rustup-init failed" }
}
Write-Host "ok        rust          $rustDir"

if (-not (Test-Path (Join-Path $rustDir 'cargo/bin/cargo-cinstall.exe'))) {
    Write-Host '=== cargo-c (compiles once, a few minutes) ==='
    $env:PATH = "$(Join-Path $rustDir 'cargo/bin');$env:PATH"
    & (Join-Path $rustDir 'cargo/bin/cargo.exe') install --quiet cargo-c
    if ($LASTEXITCODE) { throw "cargo install cargo-c failed" }
}
Write-Host "ok        cargo-c       $rustDir/cargo"

# ------------------------------------------------------------ nmake ---------
# nmake.exe is self-contained — mirrored from the local VS BuildTools install
# (OpenSSL's generated makefile needs it; clang-cl covers compile/link).
# Fallback: jom (Qt's nmake clone) on machines without VS, e.g. CI runners.
$nmakeDir = Join-Path $ToolchainRoot 'nmake'
if (-not (Test-Path (Join-Path $nmakeDir 'nmake.exe'))) {
    $msvcBin = Get-ChildItem "$env:ProgramFiles(x86)/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/bin/Hostx64/x64/nmake.exe",
        "$env:ProgramFiles/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/bin/Hostx64/x64/nmake.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending | Select-Object -First 1
    New-Item -ItemType Directory -Force -Path $nmakeDir | Out-Null
    if ($msvcBin) {
        Write-Host '=== nmake (VS BuildTools) ==='
        Copy-Item $msvcBin.FullName $nmakeDir
    } else {
        Write-Host '=== nmake (jom) ==='
        $jzip = Join-Path $Dl 'jom.zip'
        Get-File 'https://download.qt.io/official_releases/jom/jom_1_1_4.zip' $jzip
        $jstage = Join-Path $Dl 'jom-stage'
        Expand-ZipFile $jzip $jstage
        Copy-Item (Join-Path $jstage 'jom.exe') (Join-Path $nmakeDir 'nmake.exe')
        Remove-Item -Recurse -Force $jstage
    }
}
Write-Host "ok        nmake         $nmakeDir"

# ------------------------------------------------------------- ccache ------
# Compiler cache for CI/local rebuilds: clang-cl is invoked through the
# compiler launcher, unchanged TUs come back in seconds instead of a full
# recompile. Worst case (cache miss) is the same compile as without it.
$ccacheDir = Join-Path $ToolchainRoot 'ccache'
if (-not (Test-Path "$ccacheDir\ccache.exe")) {
    Write-Host '=== ccache ==='
    $zip = Join-Path $Dl 'ccache.zip'
    Get-File "https://github.com/ccache/ccache/releases/download/v$CcacheVersion/ccache-$CcacheVersion-windows-x86_64.zip" $zip
    $stage = Join-Path $Dl 'ccache-stage'
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    Expand-ZipFile $zip $stage
    New-Item -ItemType Directory -Force $ccacheDir | Out-Null
    Copy-Item (Join-Path $stage "ccache-$CcacheVersion-windows-x86_64\ccache.exe") (Join-Path $ccacheDir 'ccache.exe')
    Remove-Item -Recurse -Force $stage
}
Write-Host "ok        ccache        $ccacheDir"

# -------------------------------------------------------------- cuda --------
# Minimal CUDA toolkit tree for clang's --cuda-path (ffmpeg compiles its .cu
# kernels with clang -cuda_llvm, not nvcc): include/ headers + nvvm/libdevice.
# Official NVIDIA redist archives — ~70MB vs the multi-GB installer.
$cudaDir = Join-Path $ToolchainRoot 'cuda'
if (-not (Test-Path (Join-Path $cudaDir 'nvvm/libdevice/libdevice.10.bc'))) {
    Write-Host '=== cuda (redist subset) ==='
    $redist = 'https://developer.download.nvidia.com/compute/cuda/redist'
    $parts = @(
        "cuda_cudart/windows-x86_64/cuda_cudart-windows-x86_64-$CudartVer-archive.zip",
        "cuda_crt/windows-x86_64/cuda_crt-windows-x86_64-$CrtVer-archive.zip",
        "cccl/windows-x86_64/cccl-windows-x86_64-$CcclVer-archive.zip",
        "libnvvm/windows-x86_64/libnvvm-windows-x86_64-$LibNvvmVer-archive.zip")
    New-Item -ItemType Directory -Force -Path $cudaDir | Out-Null
    foreach ($p in $parts) {
        $zip = Join-Path $Dl (Split-Path $p -Leaf)
        Get-File "$redist/$p" $zip
        $stage = Join-Path $Dl 'cuda-stage'
        if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
        Expand-ZipFile $zip $stage
        # every archive nests under <pkg>-<ver>-archive/ — merge its contents
        $inner = Join-Path $stage ((Get-ChildItem $stage -Directory | Select-Object -First 1).Name)
        Copy-Item -Recurse -Force (Join-Path $inner '*') $cudaDir
        Remove-Item -Recurse -Force $stage
    }
}
Write-Host "ok        cuda          $cudaDir"

# libnpp — ffmpeg's --enable-libnpp probe links nppig/nppicc/nppc/nppidei/
# nppif import libs; the redist archive merges into the same cuda tree.
$NppVer = '13.2.0.93'
if (-not (Test-Path (Join-Path $cudaDir 'include/npp.h'))) {
    Write-Host '=== libnpp (redist) ==='
    $zip = Join-Path $Dl 'libnpp-archive.zip'
    Get-File "https://developer.download.nvidia.com/compute/cuda/redist/libnpp/windows-x86_64/libnpp-windows-x86_64-$NppVer-archive.zip" $zip
    $stage = Join-Path $Dl 'npp-stage'
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    Expand-ZipFile $zip $stage
    $inner = Join-Path $stage ((Get-ChildItem $stage -Directory | Select-Object -First 1).Name)
    Copy-Item -Recurse -Force (Join-Path $inner '*') $cudaDir
    Remove-Item -Recurse -Force $stage
}
Write-Host "ok        libnpp        $cudaDir"

Write-Host ''
Write-Host 'Toolchain ready. Configure deps superbuild with:'
Write-Host '  cmake -S tools/build-deps -B third_party/.build-deps -G Ninja `' -NoNewline
Write-Host ''
Write-Host '    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain/XerClangCl.cmake'
