# Build and package the Windows XER SDK using the tools/build-deps
# superbuild for project deps.
# Usage: powershell -ExecutionPolicy Bypass -File tools/native/scripts/Build-WindowsSdk.ps1 [-Tag native-v0.1]
param(
    [string]$Tag = "local"
)

$ErrorActionPreference = "Stop"
$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..\..\..")
Set-Location $repoRoot

$Version = (Get-Content (Join-Path $repoRoot "XER_VERSION.txt") -First 1).Trim()
$parts = $Version.Split(".")
if ($Version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') { throw "Invalid XER_VERSION.txt value: $Version" }
$VersionCode = [int]$parts[0] * 10000 + [int]$parts[1] * 100 + [int]$parts[2]

# Toolchain provisioning (llvm-project/clang-cl, xwin sysroot, ninja,
# busybox posix) — idempotent, skips tools already present.
powershell -ExecutionPolicy Bypass -File (Join-Path $repoRoot "Install.ps1")

# Project dependency acquisition/build is intentionally limited to the
# build-deps superbuild surface. No vcpkg/apt/pacman package installation
# happens here.
cmake -S tools/build-deps -B third_party/.build-deps -G Ninja
if ($LASTEXITCODE -ne 0) { throw "deps superbuild configure failed" }
cmake --build third_party/.build-deps
if ($LASTEXITCODE -ne 0) { throw "deps superbuild failed" }

cmake --preset windows-deps
if ($LASTEXITCODE -ne 0) { throw "Windows SDK configure failed" }
cmake --build --preset windows-deps --target XER_AudioCore audioconvert audioapplyeffect audioprobe
if ($LASTEXITCODE -ne 0) { throw "Windows SDK build failed" }

$stage = Join-Path $repoRoot "out\native-release\windows-sdk"
$zip = Join-Path $repoRoot "out\native-release\xer-windows-sdk-$Version+$VersionCode.zip"
Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path `
    (Join-Path $stage "bin"), `
    (Join-Path $stage "lib"), `
    (Join-Path $stage "include") | Out-Null

$buildRoot = Join-Path $repoRoot "out\build\windows-deps"
foreach ($binary in @(Get-ChildItem (Join-Path $buildRoot "bin") -File -Include *.dll,*.exe -Recurse -ErrorAction SilentlyContinue)) {
    Copy-Item $binary.FullName (Join-Path $stage "bin")
}
$libraries = @()
$libraries += Get-ChildItem (Join-Path $buildRoot "lib") -File -Include *.lib,*.a -Recurse -ErrorAction SilentlyContinue
$libraries += Get-ChildItem (Join-Path $repoRoot "third_party\prefix\lib") -File -Include *.lib,*.a -Recurse -ErrorAction SilentlyContinue
foreach ($library in $libraries) {
    Copy-Item $library.FullName (Join-Path $stage "lib")
}

$srcRoot = (Resolve-Path "src").Path
Get-ChildItem src -Recurse -File -Include *.h,*.hpp | ForEach-Object {
    $relative = $_.FullName.Substring($srcRoot.Length).TrimStart('\', '/')
    $target = Join-Path (Join-Path $stage "include\src") $relative
    New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
    Copy-Item $_.FullName $target
}

$generatedConfig = Join-Path $buildRoot "generated\config.h"
if (-not (Test-Path $generatedConfig)) { throw "generated config.h not found: $generatedConfig" }
Copy-Item $generatedConfig (Join-Path $stage "include\src\config.h")

Remove-Item -Force $zip -ErrorAction SilentlyContinue
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -CompressionLevel Optimal
Write-Host "Windows SDK package: $zip"
