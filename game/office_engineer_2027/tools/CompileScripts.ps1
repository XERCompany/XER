<#
.SYNOPSIS
    Compile Office Engineer 2027 C++ mission scripts and pack scripts.res.

.DESCRIPTION
    Uses LLVM clang++ and lld-link directly (not MSVC) to build one small
    Windows DLL per assets/scripts/*.cc file, then packs those DLLs into
    scripts.res with PackResources.py. The DLLs export the stable ABI from
    src/script_api.h.
#>
[CmdletBinding()]
param(
    [string]$LlvmDir = $env:LLVM_DIR,
    [string]$OutputDir = (Join-Path $PSScriptRoot '..\build\scripts'),
    [string]$ResourceOut = (Join-Path $PSScriptRoot '..\dist\scripts.res'),
    [string]$Python = 'python'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$GameRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$RepoRoot = Resolve-Path (Join-Path $GameRoot '..\..')

function Find-LlvmTool {
    param([string]$Name)
    if ($LlvmDir) {
        $candidate = Join-Path $LlvmDir "bin\$Name.exe"
        if (Test-Path $candidate) { return $candidate }
    }
    $onPath = Get-Command "$Name.exe" -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    foreach ($root in @('C:\Program Files\LLVM\bin', 'C:\tools\llvm\bin', 'C:\tools\msys64\clang64\bin')) {
        $candidate = Join-Path $root "$Name.exe"
        if (Test-Path $candidate) { return $candidate }
    }
    throw "$Name not found; install LLVM or pass -LlvmDir"
}

$clangxx = Find-LlvmTool 'clang++'
$lldlink = Find-LlvmTool 'lld-link'
$scriptDir = Join-Path $GameRoot 'assets\scripts'
$objDir = Join-Path $OutputDir 'obj'
$dllDir = Join-Path $OutputDir 'dll'
New-Item -ItemType Directory -Force -Path @($objDir, $dllDir) | Out-Null

$sources = Get-ChildItem $scriptDir -Filter '*.cc' | Sort-Object Name
if (-not $sources) { throw "no script sources in $scriptDir" }

foreach ($source in $sources) {
    $base = [IO.Path]::GetFileNameWithoutExtension($source.Name)
    $obj = Join-Path $objDir "$base.obj"
    $dll = Join-Path $dllDir "$base.dll"
    Write-Host "clang++ $($source.Name)"
    & $clangxx --target=x86_64-pc-windows-msvc -std=c++23 -O2 -Wall -Wextra `
        -I (Join-Path $GameRoot 'src') -c $source.FullName -o $obj
    if ($LASTEXITCODE -ne 0) { throw "clang++ failed for $($source.Name)" }
    & $lldlink /dll /noentry /machine:x64 /out:$dll $obj
    if ($LASTEXITCODE -ne 0) { throw "lld-link failed for $($source.Name)" }
}

$packer = Join-Path $GameRoot 'tools\PackResources.py'
& $Python $packer $ResourceOut script-dll $dllDir
if ($LASTEXITCODE -ne 0) { throw "PackResources.py failed" }
Write-Host "scripts.res: $ResourceOut"
