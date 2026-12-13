# BootstrapXERSyncDev.ps1 — build the xer_sync_dev tool from this repository (Windows).
#
# The bootstrap tool itself is compiled with MSVC; jsoncpp/curl/libarchive
# for the TOOL ONLY are installed through vcpkg — these are toolchain
# packages for xer_sync_dev, not project dependencies. Every project
# library is fetched and built exclusively by xer_sync_dev afterwards.
#
# Usage:  powershell -ExecutionPolicy Bypass -File BootstrapXERSyncDev.ps1
$ErrorActionPreference = "Stop"
Set-Location (Split-Path -Parent $MyInvocation.MyCommand.Path)

Write-Host "[Bootstrap]: xer_sync_dev toolchain"

$out = Join-Path (Get-Location) "xer_sync_dev.exe"
$sources = @((Get-ChildItem "tools/xer_sync_dev/*.cc").FullName) + "src/content/archive/archive_manager.cc"

$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
if (-not (Test-Path $vswhere)) {
    Write-Error "[Error]: Visual Studio not found — install VS 2022+ with C++ workload"
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    # Newer runner images (VS2026+) may rename component ids — fall back
    # to any installation that carries vcvars64.bat.
    $vsPath = & $vswhere -latest -products * -property installationPath
}
if (-not $vsPath) { Write-Error "[Error]: MSVC C++ tools not found" }
$vcvars = Join-Path $vsPath "VC/Auxiliary/Build/vcvars64.bat"
if (-not (Test-Path $vcvars)) { Write-Error "[Error]: vcvars64.bat not found at $vcvars" }

$vcpkgRoot = $env:VCPKG_ROOT
if (-not $vcpkgRoot) { $vcpkgRoot = "C:/vcpkg" }
$triplet = "x64-windows-static"
$inc = ""; $lib = ""
if (Test-Path (Join-Path $vcpkgRoot "vcpkg.exe")) {
    Write-Host "[Toolchain]: vcpkg install jsoncpp curl libarchive (bootstrap tool only)"
    & (Join-Path $vcpkgRoot "vcpkg.exe") install "jsoncpp:$triplet" "curl:$triplet" "libarchive:$triplet"
    $inc = Join-Path $vcpkgRoot "installed/$triplet/include"
    $lib = Join-Path $vcpkgRoot "installed/$triplet/lib"
    # A restored cache can carry a partial install (the status database
    # is not cached) — validate the headers the build actually needs and
    # force a clean reinstall when any is missing.
    $needHeaders = @("json/json.h", "curl/curl.h", "archive.h")
    $missing = @($needHeaders | Where-Object { -not (Test-Path (Join-Path $inc $_)) })
    if ($missing.Count -gt 0) {
        Write-Host "[Toolchain]: incomplete vcpkg tree ($($missing -join ', ')) — reinstalling clean"
        Remove-Item -Recurse -Force (Join-Path $vcpkgRoot "installed/$triplet") -ErrorAction SilentlyContinue
        & (Join-Path $vcpkgRoot "vcpkg.exe") install "jsoncpp:$triplet" "curl:$triplet" "libarchive:$triplet"
    }
    foreach ($h in $needHeaders) {
        if (-not (Test-Path (Join-Path $inc $h))) { Write-Error "[Error]: vcpkg header still missing: $h" }
    }
} else {
    Write-Host "[Toolchain]: vcpkg not found at $vcpkgRoot — build may fail"
}

Write-Host "[Build]: compiling xer_sync_dev with MSVC"
$incFlags = '/I"tools/xer_sync_dev" /I"src" /I"src/content/archive"'
if ($inc) { $incFlags += " /I`"$inc`"" }
$libFlags = ""
if ($lib) {
    # Static triplet: transitive deps (lzma/zstd/zlib/bz2/openssl/...) are not
    # linked automatically, so pass every .lib vcpkg installed plus the Windows
    # SDK system libs libarchive/libcurl need. Unused objects are never pulled.
    $allLibs = (Get-ChildItem (Join-Path $lib "*.lib") | ForEach-Object { $_.Name }) -join " "
    $sysLibs = "xmllite.lib ole32.lib bcrypt.lib ws2_32.lib crypt32.lib normaliz.lib user32.lib advapi32.lib wldap32.lib secur32.lib iphlpapi.lib"
    $libFlags = "/link /LIBPATH:`"$lib`" $allLibs $sysLibs"
}
$srcArgs = ($sources | ForEach-Object { "`"$_`"" }) -join " "

# Compile through a generated batch file: embedding vcvars + quoted flags
# into one cmd /c line breaks whenever the path carries spaces (cmd only
# strips outer quotes under narrow conditions, so the first token degrades
# to an empty "" command).
$bat = Join-Path $env:TEMP "xer_sync_dev_bootstrap_build.bat"
@(
    '@echo off',
    "call `"$vcvars`" >nul || exit /b 1",
    "cl /std:c++latest /O2 /EHsc /DNOMINMAX /Fe:`"$out`" $incFlags $srcArgs $libFlags"
) | Set-Content -Path $bat -Encoding ascii
& $bat
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $out)) { Write-Error "[Error]: build failed" }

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
