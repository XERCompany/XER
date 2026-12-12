# Build and package the Windows XER SDK using xer_sync_dev for project deps.
# Usage: powershell -ExecutionPolicy Bypass -File tools/native/scripts/Build-WindowsSdk.ps1 [-Tag native-v0.1]
param(
    [string]$Tag = "local"
)

$ErrorActionPreference = "Stop"
$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..\..\..")
Set-Location $repoRoot

# Dependency builds use the same llvm-mingw toolchain as the main project,
# so every archive in the shared prefix is ABI-compatible with the
# windows-xersync preset (libc++, Itanium ABI, UCRT).
$env:XER_SYNC_DEV_CMAKE_ARGS = "-DCMAKE_TOOLCHAIN_FILE=$repoRoot/cmake/platforms/mingw-llvm-x64.cmake"

$manifest = "third_party/3RD.xersyunc"
$xsd = Join-Path $repoRoot "xer_sync_dev.exe"
if (-not (Test-Path $xsd)) {
    powershell -ExecutionPolicy Bypass -File (Join-Path $repoRoot "BootstrapXERSyncDev.ps1")
}
if (-not (Test-Path $xsd)) {
    throw "xer_sync_dev.exe was not produced by BootstrapXERSyncDev.ps1"
}

# Project dependency acquisition/build is intentionally limited to the
# xer_sync_dev surface. No vcpkg/apt/pacman package installation happens here.
& $xsd sync $manifest
if ($LASTEXITCODE -ne 0) { throw "xer_sync_dev sync failed" }
& $xsd --install "abseil-cpp;ffmpeg;lame;ogg;vorbis" --manifest $manifest
if ($LASTEXITCODE -ne 0) { throw "xer_sync_dev --install failed" }
& $xsd cmake-gen $manifest
if ($LASTEXITCODE -ne 0) { throw "xer_sync_dev cmake-gen failed" }
& $xsd --cmake-build-all $manifest
if ($LASTEXITCODE -ne 0) { throw "xer_sync_dev --cmake-build-all failed" }

cmake --preset windows-xersync
cmake --build --preset windows-xersync --target XER_AudioCore audioconvert audioapplyeffect audioprobe

$stage = Join-Path $repoRoot "out\native-release\windows-sdk"
$zip = Join-Path $repoRoot "out\native-release\xer-windows-sdk-$Tag.zip"
Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path `
    (Join-Path $stage "bin"), `
    (Join-Path $stage "lib"), `
    (Join-Path $stage "include") | Out-Null

$buildRoot = Join-Path $repoRoot "out\build\windows-xersync"
Copy-Item $xsd (Join-Path $stage "bin") -ErrorAction SilentlyContinue
foreach ($binary in @(Get-ChildItem (Join-Path $buildRoot "bin") -File -Include *.dll,*.exe -Recurse -ErrorAction SilentlyContinue)) {
    Copy-Item $binary.FullName (Join-Path $stage "bin")
}
$libraries = @()
$libraries += Get-ChildItem (Join-Path $buildRoot "lib") -File -Include *.lib,*.a -Recurse -ErrorAction SilentlyContinue
$libraries += Get-ChildItem (Join-Path $repoRoot "third_party\.xersync-build\prefix\lib") -File -Include *.lib,*.a -Recurse -ErrorAction SilentlyContinue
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

Remove-Item -Force $zip -ErrorAction SilentlyContinue
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -CompressionLevel Optimal
Write-Host "Windows SDK package: $zip"
