$ErrorActionPreference = 'Stop'
$packageName = 'xer-ffmpeg'
$version     = $env:ChocolateyPackageVersion
if (-not $version) { $version = '7.1.1.1' }
# ffmpeg tags carry the upstream version: ffmpeg-v7.1.1 — the package
# revision (.1) selects the newest tag for that upstream series.
$series      = ($version -split '\.')[0..2] -join '.'
$tag         = "ffmpeg-v$series"
$asset       = "xer-ffmpeg-bin-windows-x64.zip"
$url         = "https://github.com/XERCompany/XER/releases/download/$tag/$asset"
$checksums   = "https://github.com/XERCompany/XER/releases/download/$tag/checksums.txt"

$zip         = Join-Path $env:TEMP "$packageName-$version.zip"
$dest        = Join-Path $env:ChocolateyInstall "lib\$packageName\tools"

$expected = $null
try {
    $list = (Invoke-WebRequest -UseBasicParsing -Uri $checksums).Content -split "`n"
    foreach ($line in $list) {
        if ($line -match '^([0-9a-f]{64})\s+\*?' + [regex]::Escape($asset) + '\s*$') {
            $expected = $Matches[1]; break
        }
    }
} catch { Write-Warning "checksums.txt unavailable: $($_.Exception.Message)" }

if ($expected) {
    Get-ChocolateyWebFile -packageName $packageName -url64bit $url `
        -fileFullPath $zip -checksum64 $expected -checksumType64 'sha256'
} else {
    Get-ChocolateyWebFile -packageName $packageName -url64bit $url -fileFullPath $zip
}
Get-ChocolateyUnzip -fileFullPath $zip -destination $dest
Remove-Item $zip -Force -ErrorAction SilentlyContinue
foreach ($tool in 'ffmpeg.exe','ffplay.exe','ffprobe.exe') {
    $exe = Join-Path $dest "bin\$tool"
    if (Test-Path $exe) {
        Install-BinFile -Name ($tool -replace '\.exe$','') -Path $exe
    }
}
Write-Host "XER FFmpeg installed to $dest\bin"
