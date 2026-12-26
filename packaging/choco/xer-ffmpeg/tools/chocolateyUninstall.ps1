$ErrorActionPreference = 'Stop'
foreach ($tool in 'ffmpeg','ffplay','ffprobe') {
    Uninstall-BinFile -Name $tool -ErrorAction SilentlyContinue
}
