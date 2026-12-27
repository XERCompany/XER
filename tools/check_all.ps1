# check_all.ps1 — repeatable verification pass for XER builds.
#
# Runs the project's smoke tests and reports one summary line per
# check. Agents and humans use this after any merge or refactor;
# exit code is non-zero when any check fails.
#
#   pwsh tools/check_all.ps1 [-Preset windows-deps] [-Quick]
#
# -Quick skips the slow binaries (video_editor --smoke, scanner).

param(
    [string]$Preset = "windows-deps",
    [switch]$Quick
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root "out/build/$Preset/bin"

if (-not (Test-Path $bin)) {
    Write-Host "FAIL missing build dir: $bin"
    exit 1
}

$failed = 0
$results = @()

function Invoke-Check([string]$name, [string]$exe, [string[]]$args_, [int]$timeoutSec = 120, [switch]$Required) {
    $path = Join-Path $bin $exe
    if (-not (Test-Path $path)) {
        if ($Required) {
            $script:results += "FAIL  $name  (missing $exe)"
            $script:failed = 1
        } else {
            $script:results += "SKIP  $name  (no $exe)"
        }
        return
    }
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $path
    $psi.WorkingDirectory = $bin
    if ($name -eq "XER_Media_Smoke") {
        $prefixBin = Join-Path $root "third_party/prefix/bin"
        if (Test-Path -LiteralPath (Join-Path $prefixBin "ffmpeg.exe")) {
            $psi.EnvironmentVariables["PATH"] = "$prefixBin;$env:PATH"
        }
    }
    $psi.Arguments = ($args_ -join ' ')
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    if ($name -eq "XER_AsyncIO_Regression") { $psi.EnvironmentVariables["ENGINE_ASYNC_IO_WORKERS"] = "2" }
    if ($name -eq "XER_Chat_Loopback") { $psi.EnvironmentVariables["ENGINE_ASYNC_IO_WORKERS"] = "1" }
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    try {
        $proc = [System.Diagnostics.Process]::Start($psi)
    } catch {
        $script:results += "FAIL  $name  ($($_.Exception.Message))"
        $script:failed = 1
        return
    }
    # Drain pipes asynchronously BEFORE waiting — a child that fills
    # the 4KB pipe buffer blocks on write and deadlocks a parent that
    # is only waiting for exit.
    $outTask = $proc.StandardOutput.ReadToEndAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()
    if (-not $proc.WaitForExit($timeoutSec * 1000)) {
        $proc.Kill()
        $script:results += "FAIL  $name  (timeout ${timeoutSec}s)"
        $script:failed = 1
        $proc.Dispose()
        return
    }
    $out = $outTask.Result
    $err = $errTask.Result
    $code = $proc.ExitCode
    $proc.Dispose()
    if ($code -eq 0) {
        $script:results += "PASS  $name"
        foreach ($line in ($out -split "`n")) {
            if ($line -match "^SKIP[: ]") {
                $script:results += "      $($line.Trim())"
            }
        }
    } else {
        $script:results += "FAIL  $name  exit=$code"
        $script:failed = 1
        if ($err) {
            $script:results += ($err.Trim() -split "`n" | Select-Object -First 3 | ForEach-Object { "      $_" }) -join "`n"
        }
    }
}

Write-Host "== check_all [$Preset] =="

Invoke-Check "XER_UI_Tests"      "XER_UI_Tests.exe"      @() -Required
Invoke-Check "XER_Media_Smoke"   "XER_Media_Smoke.exe"   @() -Required
Invoke-Check "XER_AsyncIO_Regression" "XER_AsyncIO_Regression.exe" @() 45 -Required
Invoke-Check "XER_Chat_Loopback" "XER_Chat_Loopback.exe" @() 30 -Required
if (-not $Quick) {
    Invoke-Check "EngineScanVST3"    "EngineScanVST3.exe"    @()
    Invoke-Check "video_editor --smoke" "video_editor.exe" @("--smoke") 30
    Invoke-Check "sd --help"            "sd.exe"           @("--help") 30
    Invoke-Check "preview"              "preview.exe"      @("--help") 15
}

$results | ForEach-Object { Write-Host $_ }
$pass = ($results | Where-Object { $_ -like "PASS*" }).Count
$fail = ($results | Where-Object { $_ -like "FAIL*" }).Count
$skip = ($results | Where-Object { $_ -like "SKIP*" }).Count
Write-Host "== $pass passed, $fail failed, $skip skipped =="
if (($pass + $fail) -eq 0) { exit 1 }
exit $failed
