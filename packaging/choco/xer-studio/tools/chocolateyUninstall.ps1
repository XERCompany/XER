$ErrorActionPreference = 'Stop'
Uninstall-BinFile -Name 'xer-studio'
$dest = Join-Path $env:ChocolateyInstall 'lib\xer-studio\tools\xer-studio'
if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
