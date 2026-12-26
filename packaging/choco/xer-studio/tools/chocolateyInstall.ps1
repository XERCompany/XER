$ErrorActionPreference = 'Stop'
# XER Studio chocolatey install — downloads the portable zip published on
# the GitHub release for this package version and verifies SHA-256 against
# the checksums.txt asset on the same release.
$packageName = 'xer-studio'
$version     = $env:ChocolateyPackageVersion
if (-not $version) { $version = '1.0.06' }
$tag         = "v$version"
$asset       = "xer-studio-windows-x64.zip"
$url         = "https://github.com/XERCompany/XER/releases/download/$tag/$asset"
$checksums   = "https://github.com/XERCompany/XER/releases/download/$tag/checksums.txt"

$zip         = Join-Path $env:TEMP "$packageName-$version.zip"
$dest        = Join-Path $env:ChocolateyInstall "lib\$packageName\tools\xer-studio"

# Resolve the expected hash from the release checksums.txt.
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

# video_editor.exe is a GUI application; expose it through a bin shim.
$exe = Join-Path $dest 'video_editor.exe'
if (Test-Path $exe) {
    Install-BinFile -Name 'xer-studio' -Path $exe
}
Write-Host "XER Studio $version installed to $dest"
