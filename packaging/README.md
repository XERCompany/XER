# XER distribution packaging

One source of truth for every channel XER Studio and XER FFmpeg ship
through. The binaries themselves are built once — by the tagged GitHub
release pipelines (`studio-release.yml`, `ffmpeg-release.yml`) — and every
channel below consumes the release assets; nothing recompiles.

| channel | artifact | how it ships |
|---------|----------|--------------|
| GitHub release | `xer-studio-windows-x64.zip`, `xer-ffmpeg-bin-windows-x64.zip`, `checksums.txt` | stable asset names: `releases/latest/download/<asset>` always works |
| wget / curl | `install/install-xer-*.ps1`, `install-xer-ffmpeg.sh` | one-liner downloads the release zip, verifies SHA-256, puts binaries on PATH |
| Chocolatey | `choco install xer-studio` / `choco install xer-ffmpeg` | nuspec in `choco/`, installs the same zip with checksum verification |
| NuGet | `XER.FFmpeg` | dev package: headers + static libs + ff tools for MSVC/clang-cl consumers |
| Docker | `ghcr.io/xercompany/xer-ffmpeg` | `docker/` — release-asset image (`Dockerfile.xer-ffmpeg`) and a from-source variant |

## Versioning

`XER_VERSION.txt` is the XER Studio version (`v<that>` tag). FFmpeg
packages follow the upstream series: tag `ffmpeg-v7.1.1`, package version
`7.1.1.<rev>` where `rev` increments for repacks of the same upstream.

## Publishing

The release workflow packs the artifacts and, when the matching secrets
exist, pushes them:

| secret | target |
|--------|--------|
| `CHOCO_API_KEY` | chocolatey.org push of both packages |
| `NUGET_API_KEY` | nuget.org push of `XER.FFmpeg` |
| — (GITHUB_TOKEN) | `ghcr.io/xercompany/xer-ffmpeg` container image |

Missing secrets skip the step cleanly, so forks can run the same workflow.

## Manual packing

```powershell
# chocolatey packages (needs choco)
choco pack packaging/choco/xer-studio/xer-studio.nuspec
choco pack packaging/choco/xer-ffmpeg/xer-ffmpeg.nuspec

# nuget dev package from an unpacked xer-ffmpeg release zip
pwsh packaging/nuget/pack-nuget.ps1 -StageDir path/to/stage -Version 7.1.1.1

# docker image (needs the linux ffmpeg asset on the release)
docker build -f packaging/docker/Dockerfile.xer-ffmpeg -t xer-ffmpeg packaging/docker
```
