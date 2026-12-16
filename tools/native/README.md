# XER Native Android / Windows SDK

`tools/native/` содержит нативные Android-приложения и релизный конвейер для артефактов XER. Общий Android JNI SDK находится в `src/jni/`, а минимальная Android-сборка нужной части `src/audio` — в `tools/native/xer_android/`.

## Приложения

| Директория | APK release asset | Назначение |
|---|---|---|
| `tools/native/AudioFXPlayer/` | `xer-audiofx-player-<tag>.apk` | realtime-плеер через AAudio; блоки обрабатываются `ProcessBlock` у `XER::Audio::FX::*` |
| `tools/native/AudioConverter/` | `xer-audio-converter-<tag>.apk` | конвертер `wav/mp3/ogg` через `XER::Audio::CodecIO` |
| `tools/native/AudioProbe/` | `xer-audio-probe-<tag>.apk` | метаданные, уровни, спектр и BPM на базе `src/audio` DSP |
| `tools/native/FxLab/` | `xer-fxlab-<tag>.apk` | офлайн-рендер цепочки эффектов в файл |
| `tools/native/XERPlayer/` | `xer-player-<tag>.apk` | музыкальный плеер с тёмной темой: плейлист, seek, repeat/shuffle, громкость, авто-переход на следующий трек |

Каждое приложение является самостоятельным Gradle-проектом:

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

Общий Kotlin/JNI API лежит в `tools/native/common-android/` и подключается в `sourceSets` каждого приложения. Kotlin-UI вызывает только `com.xer.native.sdk.XerAudioNative`; реализация этих JNI-методов находится в `src/jni/xer_jni_api.cc`.

## src/jni SDK

`src/jni/` — общий слой Android SDK поверх XER API:

- `xer_audio_file.*` — чтение/запись `wav/mp3/ogg` через `XER::Audio::CodecIO`;
- `xer_effect_chain.*` — channel-safe realtime chain над:
  - `DynamicsCompressor`,
  - `ModChorus`,
  - `ModFlanger`,
  - `ModTremolo`,
  - `ReverbAlgorithmic`,
  - `DistortionTube` / `DistortionBitcrush`,
  - `DynamicsGate` / `DynamicsExpander`,
  - `ModPhaser`,
  - `GraphicEQ` / `ParametricEQ`,
  - `AutoTuneCorrectPitch`;
- `xer_spatial_audio.*` — offline 3D Panorama Audio renderer поверх `src/audio/spatial_panorama/`;
- `xer_voice_transform.*` — offline voice effects (`chipmunk`, `helium`, `deep`, `demon`, `robot`, `alien`, `radio`, `megaphone`, `whisper`) поверх `FxVoiceTransformer`;
- `xer_audio_player.*` — AAudio output и realtime processing;
- `xer_audio_analyzer.*` — probe/levels/spectrum/BPM;
- `xer_fx_lab.*` — offline file-to-file rendering;
- `xer_jni_api.cc` — JNI entry points для всех приложений.

`tools/native/xer_android/CMakeLists.txt` сознательно не собирает полный desktop-oriented `XER_AudioCore`: он компилирует только нужные `src/audio/effects_rack/*.cc`, codec/DSP файлы и минимальные `async_io` support-файлы в статическую `libxer_native_audio.a` с теми же include-root'ами (`src/`, `src/audio`), что использует основной XER.

WAV работает полностью внутри XER codec implementation. MP3/OGG идут через существующие XER codec wrappers; если FFmpeg/lame backend не был собран для выбранного Android ABI, приложение показывает явную ошибку backend unavailable вместо скрытого fallback на стороннюю системную библиотеку.

## 3D Panorama Audio

`src/audio/spatial_panorama/` — фирменная подсистема пространственного рендеринга XER, вдохновленная HRTF/Ambisonics/surround-подходами:

- `HrtfDirectionalModel` — аналитическая HRTF-модель направления: межушная задержка (ITD), межушный уровень (ILD/head shadow), pinna-notch и rear-shadow cues;
- `DepthMap` — editable depth map для distance-dependent gain, air absorption lowpass, reflection/reverb sends;
- `BinauralPanner` — realtime/offline mono→binaural renderer с fractional ITD, pinna/head filtering, room reflections и externalization control;
- `PanoramaRenderer` — вывод в `binaural`, `stereo`, `5.1`, `7.1` или first-order Ambisonics (`foa`, ACN/SN3D);
- `FxSpatialPanorama` — удобная `ProcessBlock` facade для интеграции в существующую FX-архитектуру.

Координаты задаются как azimuth/elevation/distance. В `FxLab` есть offline-команда `Render 3D Panorama WAV`; многоканальные режимы сохраняются только в WAV, чтобы не потерять порядок каналов при compressed encoding.

## PCM и voice effects

`src/audio/file_io_codecs/pcm_format.h` добавляет platform-neutral PCM conversion API: unsigned 8-bit, signed 16/24/32-bit, float32/float64, endianness и layout metadata mono/stereo/5.1/7.1.

`src/audio/effects_rack/fx_voice_transformer.h` добавляет voice transformation presets в стиле современных social-video voice effects: pitch/formant shift, ring modulation, band limiting, noise injection и saturation. `FxLab` экспонирует их через кнопку `Render voice effect`.

## Правило зависимостей

**Библиотеки проекта — только через tools/build-deps.** Для `tools/native` запрещено добавлять `apt`, `vcpkg`, `pacman`, CocoaPods, Maven artifact или скачанный вручную binary dependency как способ получить проектные native libraries. Допустимы только toolchain-пакеты, необходимые чтобы собрать сам тулчейн (`Install.ps1`).

Весь проект переведён на ту же модель: зависимости собираются суперсборкой в общий prefix `third_party/prefix`, MSYS2/vcpkg/pacman не используются нигде.

Основная последовательность (Windows):

```powershell
powershell -ExecutionPolicy Bypass -File Install.ps1
cmake -S tools/build-deps -B third_party/.build-deps -G Ninja
cmake --build third_party/.build-deps
```

## Локальная сборка Android

Требования:

- JDK 17;
- Android SDK Platform 35;
- Android NDK с `build/cmake/android.toolchain.cmake`;
- CMake 3.22.1+;
- Gradle 8.10.x или Android Studio с совместимым Android Gradle Plugin.

Пример без Android Studio:

```bash
cd tools/native/AudioFXPlayer
export XER_DEPS_PREFIX="$PWD/../../../third_party/prefix-android"
gradle --no-daemon assembleRelease
```

Аналогично для `AudioConverter`, `AudioProbe` и `FxLab`. APK появится в:

```text
app/build/outputs/apk/release/app-release.apk
```

На Windows локальную Android-сборку удобнее делать через Android Studio: открыть конкретную директорию `tools/native/<App>/`, дождаться Gradle sync и запустить `assembleRelease`. Если ABI-префикс с compressed codecs не подготовлен, CMake соберёт self-contained WAV/FX subset и compressed backend будет сообщать явную ошибку.

## Windows SDK package

`tools/native/scripts/Build-WindowsSdk.ps1` выполняет:

1. `Install.ps1` — провижининг тулчейна в `third_party/toolchains/`;
2. `cmake -S tools/build-deps -B third_party/.build-deps` — конфигурация суперсборки;
3. `cmake --build third_party/.build-deps` — сборка всех зависимостей в `third_party/prefix`;
4. CMake preset `windows-deps`;
5. сборку `XER_AudioCore audioconvert audioapplyeffect audioprobe`;
6. упаковку `bin/`, `include/`, `lib/` в `xer-windows-sdk-<tag>.zip`.

Layout пакета:

```text
xer-windows-sdk-<tag>.zip
  bin/       # dll/exe из Windows build output
  include/   # публичные заголовки src/**, включая src/audio/**
  lib/       # статические .a/.lib и import libraries из XER/deps build
```

## Релиз по тегу

Workflow `.github/workflows/native-release.yml` запускается:

- при push тега `native-v*`;
- вручную через `workflow_dispatch` с explicit `release_tag`.

Jobs:

- `windows-sdk` — создает `xer-windows-sdk-<tag>.zip`;
- `android-apks` — matrix по четырем приложениям, каждый APK загружается отдельным release asset:
  - `xer-audiofx-player-<tag>.apk`,
  - `xer-audio-converter-<tag>.apk`,
  - `xer-audio-probe-<tag>.apk`,
  - `xer-fxlab-<tag>.apk`.

Публикация выполняется только в GitHub Releases через `gh release create ... || gh release upload ... --clobber`; `actions/upload-artifact` не используется. Параллельные jobs могут гоняться за первым созданием release, поэтому после fallback upload есть короткий retry-loop.

Пример:

```bash
git tag native-v0.1.0
git push origin native-v0.1.0
```

После завершения workflow в release `native-v0.1.0` должны появиться один Windows SDK zip и четыре отдельных APK.
