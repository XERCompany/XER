# BootstrapXERSyncDev.ps1 — build the xer_sync_dev tool from this repository (Windows).
#
# Default path: MSVC + vcpkg toolchain libraries. When XER_SYNC_DEV_MSYS2_ROOT
# points at an MSYS2 clang64 root (used by CI), the script instead compiles with
# clang++ and the already-installed MSYS2 jsoncpp/curl/libarchive toolchain
# packages. Project libraries are still managed only by xer_sync_dev itself.
#
# Usage:  powershell -ExecutionPolicy Bypass -File BootstrapXERSyncDev.ps1
$ErrorActionPreference = "Stop"
Set-Location (Split-Path -Parent $MyInvocation.MyCommand.Path)

Write-Host "[Bootstrap]: xer_sync_dev toolchain"

$out = Join-Path (Get-Location) "xer_sync_dev.exe"
$sources = @((Get-ChildItem "tools/xer_sync_dev/*.cc").FullName) + "src/content/archive/archive_manager.cc"
$msysRoot = $env:XER_SYNC_DEV_MSYS2_ROOT
if ($msysRoot) {
    $clang = Join-Path $msysRoot "bin/clang++.exe"
    if (-not (Test-Path $clang)) {
        Write-Error "[Error]: XER_SYNC_DEV_MSYS2_ROOT is set but clang++ was not found: $clang"
    }
    Write-Host "[Build]: compiling xer_sync_dev with MSYS2 clang++"
    $env:PATH = (Join-Path $msysRoot "bin") + ";" + $env:PATH
    $clangArgs = @(
        "-std=c++2b",
        "-O2",
        "-o", $out
    ) + $sources + @(
        "-Itools/xer_sync_dev",
        "-Isrc",
        "-Isrc/content/archive",
        "-I" + (Join-Path $msysRoot "include"),
        "-I" + (Join-Path $msysRoot "include/jsoncpp"),
        "-L" + (Join-Path $msysRoot "lib"),
        "-ljsoncpp",
        "-lcurl",
        "-larchive",
        "-pthread"
    )
    & $clang @clangArgs
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $out)) {
        Write-Error "[Error]: MSYS2 xer_sync_dev build failed"
    }

    Write-Host "[Verify]: selftest"
    & $out selftest
    if ($LASTEXITCODE -ne 0) {
        Write-Error "[Error]: selftest failed"
    }
    Write-Host "[Installer]: done -> $out"
    exit 0
}

$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
if (-not (Test-Path $vswhere)) {
    Write-Error "[Error]: Visual Studio not found — install VS 2022 with C++ workload"
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { Write-Error "[Error]: MSVC C++ tools not found" }
$vcvars = Join-Path $vsPath "VC/Auxiliary/Build/vcvars64.bat"

$vcpkgRoot = $env:VCPKG_ROOT
if (-not $vcpkgRoot) { $vcpkgRoot = "C:/vcpkg" }
$triplet = "x64-windows-static"
$inc = ""; $lib = ""
if (Test-Path (Join-Path $vcpkgRoot "vcpkg.exe")) {
    Write-Host "[Toolchain]: vcpkg install jsoncpp curl libarchive"
    & (Join-Path $vcpkgRoot "vcpkg.exe") install "jsoncpp:$triplet" "curl:$triplet" "libarchive:$triplet" | Out-Null
    $inc = Join-Path $vcpkgRoot "installed/$triplet/include"
    $lib = Join-Path $vcpkgRoot "installed/$triplet/lib"
} else {
    Write-Host "[Toolchain]: vcpkg not found at $vcpkgRoot — build may fail"
}

Write-Host "[Build]: compiling xer_sync_dev with MSVC"
$incFlags = '/I"tools/xer_sync_dev" /I"src" /I"src/content/archive"'
if ($inc) { $incFlags += " /I`"$inc`"" }
$libFlags = ""
if ($lib) { $libFlags = "/LIBPATH:`"$lib`" jsoncpp.lib libcurl.lib archive.lib" }
$srcArgs = ($sources | ForEach-Object { "`"$_`"" }) -join " "

cmd /c "`"$vcvars`" && cl /std:c++latest /O2 /EHsc /Fe:`"$out`" $incFlags $srcArgs $libFlags"
if (-not (Test-Path $out)) { Write-Error "[Error]: build failed" }

Write-Host "[Verify]: selftest"
& $out selftest
if ($LASTEXITCODE -eq 0) {
    Write-Host "[Installer]: done -> $out"
    Write-Host ""
    Write-Host "Ready. Examples:"
    Write-Host "  .\xer_sync_dev.exe --search ffmpeg"
    Write-Host "  .\xer_sync_dev.exe --install `"ffmpeg;v8`" --manifest third_party/3RD.xersyunc"
    Write-Host "  .\xer_sync_dev.exe --cmake-build-all third_party/3RD.xersyunc"
} else {
    Write-Error "[Error]: selftest failed"
}
