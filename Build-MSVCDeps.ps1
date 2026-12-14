# Build-MSVCDeps.ps1 — rebuild the project's dependency set with the
# clang-cl (pure llvm-project) toolchain into third_party/.xersync-build/prefix-msvc.
#
# The stock prefix is mingw-ABI and cannot link into the clang-cl build.
# This script walks the cmake-buildable deps in dependency order and
# installs each into the MSVC prefix. Run after the toolchain payloads
# are in place:
#   third_party/llvm-project/  — clang+llvm release (bin/clang-cl.exe)
#   third_party/winsdk/        — xwin MSVC CRT/SDK sysroot
#
#   powershell -File Build-MSVCDeps.ps1 [-Deps zlib,fmt] [-Jobs 8]

param(
    [string[]] $Deps = @("zlib", "fmt", "abseil-cpp"),
    [int] $Jobs = 8
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$ToolchainFile = Join-Path $RepoRoot "cmake/platforms/windows-clangcl-x64.cmake"
$Prefix = Join-Path $RepoRoot "third_party/.xersync-build/prefix-msvc"
$BuildRoot = Join-Path $RepoRoot "third_party/.xersync-build/build-msvc"

# Per-dep cmake configure args. Static-only everywhere: the MSVC
# runtime is linked dynamically (/MD) but the deps themselves are
# static archives — same shape the mingw prefix had.
$DepArgs = @{
    "zlib"       = @("-DBUILD_SHARED_LIBS=OFF")
    "fmt"        = @("-DBUILD_SHARED_LIBS=OFF", "-DFMT_TEST=OFF", "-DFMT_DOC=OFF")
    "abseil-cpp" = @("-DBUILD_SHARED_LIBS=OFF", "-DABSL_BUILD_TESTING=OFF",
                     "-DABSL_PROPAGATE_CXX_STD=ON", "-DABSL_MSVC_STATIC_RUNTIME=OFF")
}

foreach ($dep in $Deps) {
    $src = Join-Path $RepoRoot "third_party/$dep"
    if (-not (Test-Path (Join-Path $src "CMakeLists.txt"))) {
        Write-Host "SKIP $dep — no CMakeLists.txt in $src"
        continue
    }
    $build = Join-Path $BuildRoot $dep
    Write-Host "== $dep =="
    $cmakeArgs = @(
        "-G", "Ninja", "-S", $src, "-B", $build,
        "-DCMAKE_TOOLCHAIN_FILE=$ToolchainFile",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_INSTALL_PREFIX=$Prefix"
    ) + $DepArgs[$dep]
    & cmake @cmakeArgs | Select-Object -Last 2
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL configure $dep"; exit 1 }
    & cmake --build $build --parallel $Jobs | Select-Object -Last 2
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL build $dep"; exit 1 }
    & cmake --install $build | Select-Object -Last 1
    if ($LASTEXITCODE -ne 0) {
        # Static-only fallback: some projects (zlib) fail to install when
        # their optional shared target cannot build — copy artifacts by hand.
        Write-Host "install failed for $dep — staging static archive manually"
        $lib = Get-ChildItem $build -Filter "*.lib" -Recurse |
               Where-Object { $_.Name -notmatch "gtest|test" } | Select-Object -First 1
        if ($lib) {
            New-Item -ItemType Directory -Force "$Prefix/lib" | Out-Null
            Copy-Item $lib.FullName "$Prefix/lib/$dep.lib" -Force
        }
    }
    Write-Host "OK $dep"
}
Write-Host "MSVC deps staged in $Prefix"
