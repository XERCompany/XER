<#
.SYNOPSIS
    One-command Windows build for Office Engineer 2027.

.DESCRIPTION
    Pipeline:
      1. build xer_sync_dev and sync the xbyak dependency through
         third_party\3RD.xersyunc;
      2. build office_engineer_2027 with the repo's Windows clang preset;
      3. compile C++ mission scripts into dist\scripts.res through LLVM;
      4. generate/pack dist\texture.res;
      5. compile/pack dist\shaders.res;
      6. build the Blender ship map into dist\vlevels.resmap.

    NVIDIA DLSS 5 and Reflex are optional licensed SDK integrations. Set
    NVIDIA_DLSS_SDK/NVIDIA_NGX_SDK and NVIDIA_REFLEX_SDK before shipping the
    renderer backend; the runtime probe is available through
    office_engineer_2027.exe --features.
#>
[CmdletBinding()]
param(
    [string]$Preset = 'windows-clang-msys2',
    [string]$LlvmDir = $env:LLVM_DIR,
    [string]$Blender = $env:BLENDER_PATH,
    [string]$Python = 'python',
    [switch]$SkipDeps,
    [switch]$SkipGameBuild,
    [switch]$SkipScripts,
    [switch]$SkipTextures,
    [switch]$SkipShaders,
    [switch]$SkipLevel,
    [switch]$AllowShaderSourceFallback
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$GameRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$RepoRoot = Resolve-Path (Join-Path $GameRoot '..\..')
$ToolsRoot = $PSScriptRoot
$BinDir = Join-Path $RepoRoot "out\build\$Preset\bin"

function Step([string]$Message) {
    Write-Host "`n=== $Message" -ForegroundColor Cyan
}

if (-not $SkipDeps) {
    Step 'xer_sync_dev: build dependency tool'
    & (Join-Path $RepoRoot 'Build.ps1') -Preset $Preset -Target xer_sync_dev
    if ($LASTEXITCODE -ne 0) { throw 'xer_sync_dev build failed' }

    $xsd = Join-Path $BinDir 'xer_sync_dev.exe'
    if (-not (Test-Path $xsd)) { throw "xer_sync_dev.exe missing at $xsd" }
    Step 'xer_sync_dev: sync game dependencies (xbyak, sdl2)'
    foreach ($dep in @('xbyak', 'sdl2')) {
        & $xsd sync (Join-Path $RepoRoot 'third_party\3RD.xersyunc') --dep $dep
        if ($LASTEXITCODE -ne 0) { throw "xer_sync_dev $dep sync failed" }
    }
}

if (-not $SkipGameBuild) {
    Step 'LLVM/CMake: build office_engineer_2027'
    & (Join-Path $RepoRoot 'Build.ps1') -Preset $Preset -Target office_engineer_2027
    if ($LASTEXITCODE -ne 0) { throw 'office_engineer_2027 build failed' }
}

if (-not $SkipScripts) {
    Step 'LLVM: compile scripts.res'
    $scriptArgs = @{ Python = $Python }
    if ($LlvmDir) { $scriptArgs.LlvmDir = $LlvmDir }
    & (Join-Path $ToolsRoot 'CompileScripts.ps1') @scriptArgs
    if ($LASTEXITCODE -ne 0) { throw 'scripts.res build failed' }
}

if (-not $SkipTextures) {
    Step 'Textures: build texture.res'
    & (Join-Path $ToolsRoot 'BuildTextures.ps1') -Python $Python
    if ($LASTEXITCODE -ne 0) { throw 'texture.res build failed' }
}

if (-not $SkipShaders) {
    Step 'Shaders: build shaders.res'
    $shaderArgs = @{ Python = $Python }
    if ($AllowShaderSourceFallback) { $shaderArgs.AllowSourceFallback = $true }
    & (Join-Path $ToolsRoot 'CompileShaders.ps1') @shaderArgs
    if ($LASTEXITCODE -ne 0) { throw 'shaders.res build failed' }
}

if (-not $SkipLevel) {
    Step 'Blender: build vlevels.resmap'
    $levelArgs = @{ Python = $Python }
    if ($Blender) { $levelArgs.Blender = $Blender }
    & (Join-Path $ToolsRoot 'BuildLevel.ps1') @levelArgs
    if ($LASTEXITCODE -ne 0) { throw 'vlevels.resmap build failed' }
}

Step 'Done'
Write-Host "game      : $(Join-Path $BinDir 'office_engineer_2027.exe')"
Write-Host "resources : $(Join-Path $GameRoot 'dist')"
