# XER native Android apps and Windows SDK

This directory contains the Android apps, shared Java bindings and release
scripts. The [JNI layer](../../src/jni) exposes XER's C++ APIs.
[`xer_android`](xer_android/CMakeLists.txt) builds the subset of XER that
the apps use, including the portable audio code and MVE scanner.

## Applications

Each app has its own Gradle project. The release workflow names each APK
`<asset stem>-<version>+<versionCode>.apk`.

| Project | Asset stem | What it does |
| --- | --- | --- |
| [AudioFXPlayer](AudioFXPlayer/) | `xer-audiofx-player` | Plays through AAudio and calls `ProcessBlock` on `XER::Audio::FX` effects in real time |
| [AudioConverter](AudioConverter/) | `xer-audio-converter` | Converts WAV, MP3 and OGG with `XER::Audio::CodecIO` |
| [AudioProbe](AudioProbe/) | `xer-audio-probe` | Reports file metadata, levels, spectrum and BPM using XER audio DSP |
| [FxLab](FxLab/) | `xer-fxlab` | Renders an effects chain to a file offline |
| [XERPlayer](XERPlayer/) | `xer-player` | Provides a dark music player with playlists, seeking, repeat, shuffle, volume and automatic track advance |
| [XerApiConsole](XerApiConsole/) | `xer-api-console` | Lets you browse and invoke native XER operations |
| [QRCodeVision](QRCodeVision/) | `xer-qrcode-vision` | Scans QR codes, barcodes and documents, and creates styled QR codes with MVE |

## QRCodeVision

The **Scan** tab accepts camera frames and imported photos. Photo import
works without camera permission. Processing runs locally. The app stops the
camera when you switch tabs, review a still image or put the app in the
background.

- **Codes.** Select one of up to eight QR codes per frame or an EAN-13,
  EAN-8, UPC-A, Code 128, Code 39 or ITF-14 barcode. Numbers on the outlines
  match the result list. Tap **Capture** to review a still frame. HTTP and
  HTTPS links open only when you tap them.
- **Document.** Keep all four corners in view. Tap **Capture** or enable
  automatic capture. MVE checks image quality and stable page boundaries
  over four consecutive frames. Select **Color**, **Grayscale** or
  **Black & white** and save a PNG with the system file picker.
- **Photo import.** The file size limit is 48 MiB. The app applies EXIF
  orientation and limits the long edge to 2048 pixels before analysis.
  Changing page modes always starts from the prepared source photo.
- **Create and Style.** Generate a QR code, then customize its colors,
  logo and background.

[`XerVision.CameraStream`](common-android/src/main/java/com/xer/nativesdk/XerVision.java)
passes the visible portion of a direct CameraX luma buffer, including byte
strides for rows and pixels, to [`xer_mve_api.cc`](../../src/jni/xer_mve_api.cc).
Each camera session uses one analysis thread. Resuming the camera or changing
modes creates a new stream with its own stability counter. Photos use
`XerVision.analyzePhoto` and `XerVision.scanDocument`. The
[MVE guide](../../docs/wiki/architecture/mve.md) covers the API and the
differences between mobile scanning and desktop inference.

From `tools/native/QRCodeVision`, run `gradle :app:testDebugUnitTest` to check
the UI and MVE response handling. After building the native dependencies,
run `gradle :app:connectedDebugAndroidTest` with an attached device or
emulator to exercise JNI on synthetic frames.

## Project layout

A typical app has the following files.

```text
<App>/
  settings.gradle.kts
  build.gradle.kts
  gradle.properties
  app/
    build.gradle.kts
    src/main/AndroidManifest.xml
    src/main/cpp/CMakeLists.txt
    src/main/cpp/native_bridge.cpp
    src/main/java/.../MainActivity.kt
```

Each app includes [`common-android`](common-android/) in its Gradle
`sourceSets`. The Kotlin UI calls Java classes in `com.xer.nativesdk`
such as `XerAudio` and `XerVision`. `XerNative` dispatches shared calls to
the JNI implementation.

## JNI SDK

The [`src/jni`](../../src/jni/) directory contains the shared Android layer.

| Source | Responsibility |
| --- | --- |
| `xer_audio_file.*` | Read and write WAV, MP3 and OGG through `XER::Audio::CodecIO` |
| `xer_effect_chain.*` | Process a real-time effects chain while preserving channel layout |
| `xer_spatial_audio.*` | Render offline 3D Panorama Audio through `src/audio/spatial_panorama/` |
| `xer_voice_transform.*` | Apply `FxVoiceTransformer` presets offline |
| `xer_audio_player.*` | Send processed audio to AAudio in real time |
| `xer_audio_analyzer.*` | Probe files and measure levels, spectrum and BPM |
| `xer_fx_lab.*` | Render from one file to another offline |
| `xer_mve_api.cc` | Scan images and camera planes, correct document perspective and generate QR codes |
| `xer_jni_api.cc`, `xer_dispatcher_api.cc` | Expose JNI entry points and dispatch module operations |

The effects chain includes `DynamicsCompressor`, `ModChorus`, `ModFlanger`,
`ModTremolo`, `ReverbAlgorithmic`, `DistortionTube`, `DistortionBitcrush`,
`DynamicsGate`, `DynamicsExpander`, `ModPhaser`, `GraphicEQ`, `ParametricEQ`
and `AutoTuneCorrectPitch`.

The Android CMake project builds `libxer_native_audio.a` from selected
`src/audio/effects_rack`, codec, DSP, `async_io` and other portable XER
sources. It retains the desktop include roots `src/` and `src/audio` while
avoiding the desktop device dependencies of `XER_AudioCore`. WAV uses XER's
own codec. MP3 and OGG use the XER codec wrappers. Missing required dependency
files stop CMake configuration. If a codec backend is unavailable at runtime,
the app reports an error.

## 3D Panorama Audio

[`src/audio/spatial_panorama/`](../../src/audio/spatial_panorama/) implements
spatial rendering with HRTF, Ambisonics and surround techniques. Positions use
azimuth, elevation and distance.

- `HrtfDirectionalModel` models interaural time and level differences, head
  shadow, pinna notches and rear shadow.
- `DepthMap` controls gain with distance, air absorption through low-pass
  filtering and the levels sent to reflections and reverb.
- `BinauralPanner` renders mono to binaural audio in real time or offline
  with fractional delays, pinna and head filtering, room reflections and
  externalization control.
- `PanoramaRenderer` outputs binaural audio, stereo, 5.1, 7.1 or first-order
  Ambisonics (`foa` with ACN/SN3D).
- `FxSpatialPanorama` exposes `ProcessBlock` for the existing effects chain.

Use **Render 3D Panorama WAV** in FxLab for offline rendering. Multichannel
modes save to WAV to preserve channel order.

## PCM and voice effects

[`pcm_format.h`](../../src/audio/file_io_codecs/pcm_format.h) provides
portable conversion for unsigned 8-bit PCM, signed 16/24/32-bit PCM and
32/64-bit floats. It records endianness and mono, stereo, 5.1 or 7.1 layouts.

[`fx_voice_transformer.h`](../../src/audio/effects_rack/fx_voice_transformer.h)
combines pitch and formant shifts, ring modulation, band limiting, noise
and saturation. FxLab exposes these presets through **Render voice effect**.
The presets are `chipmunk`, `helium`, `deep`, `demon`, `robot`, `alien`,
`radio`, `megaphone` and `whisper`.

## Native dependencies

Use [`tools/build-deps`](../build-deps/) for all project native libraries.
Keep system package managers and prebuilt downloads limited to toolchain
setup. Do not add project native libraries through apt, vcpkg, MSYS2, pacman,
CocoaPods, Maven artifacts or manually downloaded binaries.

On Windows, run the following commands from the repository root. The
superbuild installs dependencies in `third_party/prefix`.

```powershell
powershell -ExecutionPolicy Bypass -File Install.ps1
cmake -S tools/build-deps -B third_party/.build-deps -G Ninja
cmake --build third_party/.build-deps
```

## Build an Android APK locally

Use JDK 17, Android SDK Platform 35, an Android NDK with
`build/cmake/android.toolchain.cmake`, CMake 3.22.1, Ninja and Gradle
8.10.x or Android Studio with a compatible Android Gradle Plugin. The release
workflow uses Gradle 8.10.2.

Run the dependency script from the XER root with a configured Android SDK
and NDK. By default it builds `arm64-v8a`, `armeabi-v7a` and `x86_64`. Each
ABI needs its own prefix under `third_party/prefix-native/`.

```bash
tools/native/scripts/Build-AndroidDeps.sh
export XER_DEPS_PREFIX="$PWD/third_party/prefix-native"
cd tools/native/AudioFXPlayer
gradle --no-daemon assembleRelease
```

Substitute the project directory for any other app. The output is
`app/build/outputs/apk/release/app-release.apk` inside that project.
For an arm64-only QRCodeVision build, prepare the `arm64-v8a` prefix and run
`XER_ANDROID_ABIS=arm64-v8a gradle --no-daemon assembleRelease` from
`tools/native/QRCodeVision`.

On Windows, open `tools/native/<App>/` in Android Studio, wait for Gradle
sync and run `assembleRelease`. Make the ABI prefixes available before
building. The native build checks the required headers and libraries.

## Windows SDK package

[`Build-WindowsSdk.ps1`](scripts/Build-WindowsSdk.ps1) reads the version
from `XER_VERSION.txt` and performs these steps.

1. Run `Install.ps1` to provision `third_party/toolchains/`.
2. Configure `tools/build-deps` in `third_party/.build-deps` and build the
   dependency prefix.
3. Configure the main project with `cmake --preset windows-deps`.
4. Build `XER_AudioCore`, `audioconvert`, `audioapplyeffect` and `audioprobe`.
5. Package the binaries, headers, generated configuration and libraries
   under `out/native-release/`.

```text
xer-windows-sdk-<version>+<versionCode>.zip
  bin/          Windows DLLs and executables
  include/src/  XER headers, including audio headers and generated config.h
  lib/          Static and import libraries from XER and its dependencies
```

## Publish a native release

[`native-release.yml`](../../.github/workflows/native-release.yml) runs on a
`native-v*` tag push or manual `workflow_dispatch` with `release_tag`. Use a
tag that matches `XER_VERSION.txt`. The numeric version code is
`major * 10000 + minor * 100 + patch`. For a manual Windows SDK release,
set `windows_only` to skip the Android jobs.

- `windows-sdk` publishes the SDK ZIP.
- `android-deps` builds temporary prefix archives for the three release ABIs.
- `android-apks` builds all seven apps and publishes the APKs and
  `xer-android-version.json`. QRCodeVision also publishes the arm64 copies
  `xer_qrcode_vision.apk` and `xer_qrcode_vision_arm64.apk`.

Tagged releases keep the versioned assets. The rolling `latest` release
uses `+latest` in place of the numeric version code and includes the
QRCodeVision arm64 copies.

To publish by tag, first commit the version change to `main`. Run the
following commands at that commit when you are ready to publish.

```bash
version="$(tr -d '[:space:]' < XER_VERSION.txt)"
git tag "native-v$version" HEAD
git push origin "refs/tags/native-v$version"
```
