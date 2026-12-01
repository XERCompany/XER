# BootstrapXERSyncDev.ps1 — build the xer_sync_dev tool from this repository (Windows).
#
# 1. locates MSVC (VS 2022 C++ workload)
# 2. installs toolchain deps via vcpkg (jsoncpp, curl, libarchive — toolchain-level;
#    project libraries are managed by xer_sync_dev itself)
# 3. compiles tools/xer_sync_dev into .\xer_sync_dev.exe
# 4. runs selftest
#
# Library configuration is NOT in the tool — it is read at runtime from
# XERCompany/XERSyncDevRaw (libraries/<name>/XERRaw.txt, deps-config.json).
#
# Usage:  powershell -ExecutionPolicy Bypass -File BootstrapXERSyncDev.ps1
$ErrorActionPreference = "Stop"
Set-Location (Split-Path -Parent $MyInvocation.MyCommand.Path)

Write-Host "[Bootstrap]: xer_sync_dev toolchain"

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

Write-Host "[Build]: compiling xer_sync_dev"
$sources = @((Get-ChildItem "tools/xer_sync_dev/*.cc").FullName) + "src/content/archive/archive_manager.cc"
$out = Join-Path (Get-Location) "xer_sync_dev.exe"
$incFlags = '/I"tools/xer_sync_dev" /I"src" /I"src/content/archive"'
if ($inc) { $incFlags += " /I`"$inc`"" }
$libFlags = ""
if ($lib) { $libFlags = "/LIBPATH:`"$lib`" jsoncpp.lib libcurl.lib archive.lib" }
$srcArgs = ($sources | ForEach-Object { "`"$_`"" }) -join " "

cmd /c "`"$vcvars`" && cl /std:c++latest /O2 /EHsc /Fe:`"$out`" $incFlags $srcArgs $libFlags"
if (-not (Test-Path $out)) { Write-Error "[Error]: build failed" }

Write-Host "[Verify]: selftest"
& $out --selftest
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
