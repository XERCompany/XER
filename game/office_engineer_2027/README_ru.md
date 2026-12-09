# Office Engineer 2027

Windows-x64 игровой проект внутри XER. Текущий этап — играбельный прототип обучения (SDL2 top-down окно при наличии SDL2, иначе консольный режим) и полный ресурсный пайплайн для перехода к 3D-версии.

## Сюжет первого запуска

Главный герой — инженер на корабле «Тихое море». При первом запуске игрок получает три последовательных задания:

1. найти LAN-провод;
2. подключить роутер к коммутатору;
3. проверить соединение на ноутбуке или компьютере.

Каждое задание имеет цепочку подсказок: команда `подсказка` выдаёт следующий шаг, включая направление движения и точную команду взаимодействия.

## Быстрый запуск на Windows

```powershell
cd game\office_engineer_2027\tools
.\BuildOfficeEngineer.ps1 -AllowShaderSourceFallback
```

Полный пайплайн выполняет:

- сборку `xer_sync_dev` и синхронизацию `xbyak`/`sdl2` через `third_party\3RD.xersyunc`;
- сборку `office_engineer_2027.exe` пресетом `windows-clang-msys2`;
- компиляцию C++-скриптов заданий в DLL и упаковку `dist\scripts.res`;
- генерацию процедурных PNG и упаковку `dist\texture.res`;
- компиляцию HLSL через `dxc.exe` и упаковку `dist\shaders.res`;
- построение карты Blender и компиляцию `dist\vlevels.resmap`.

Если Blender или DirectX Shader Compiler ещё не установлены, этапы можно временно пропустить:

```powershell
.\BuildOfficeEngineer.ps1 -SkipLevel -SkipShaders
```

Запуск прототипа:

```powershell
..\..\..\out\build\windows-clang-msys2\bin\office_engineer_2027.exe
```

Проверки:

```powershell
office_engineer_2027.exe --selftest
office_engineer_2027.exe --features
office_engineer_2027.exe --inspect-pack ..\dist\scripts.res
```

## Инструменты

| Инструмент | Назначение |
|---|---|
| `tools\BuildOfficeEngineer.ps1` | единый Windows-пайплайн игры и ресурсов |
| `tools\CompileScripts.ps1` | `clang++` + `lld-link`: `.cc` → DLL → `scripts.res` |
| `tools\BuildTextures.ps1` | процедурные текстуры → `texture.res` |
| `tools\CompileShaders.ps1` | HLSL → `.cso` → `shaders.res` |
| `tools\BuildLevel.ps1` | Blender scene → JSON/GLB → `vlevels.resmap` |
| `tools\PackResources.py` | общий упаковщик формата `XERRES01` |
| `blender\build_quiet_sea_map.py` | процедурная детализированная карта «Тихое море» |

## Форматы ресурсов

Все четыре файла используют один контейнер `XERRES01`:

- `scripts.res` — скомпилированные DLL игровых C++-скриптов;
- `texture.res` — PNG-текстуры корабля;
- `shaders.res` — `.cso` после `dxc` или HLSL-source fallback;
- `vlevels.resmap` — `quiet_sea.json` и `quiet_sea.glb` из Blender.

`src\resource_pack.cc` уже умеет читать индекс контейнера; `--inspect-pack` показывает имена, типы, смещения и размеры записей.

## Blender-карта

Скрипт `blender\build_quiet_sea_map.py` использует встроенные Blender add-ons (`io_scene_gltf2` и, когда доступен, `add_mesh_extra_objects`) и создаёт:

- каюту инженера;
- коридор с направляющими полосами;
- серверную с роутером, коммутатором, шкафом и LAN-кабелем;
- инженерный отсек с ноутбуком и монитором диагностики;
- entity-маркеры `player_start`, `lan_cable_pickup`, `router_port`, `switch_uplink`, `laptop_terminal`.

Ручной запуск:

```powershell
blender --background --python blender\build_quiet_sea_map.py -- `
  --json build\levels\quiet_sea.json --glb build\levels\quiet_sea.glb
python tools\PackResources.py dist\vlevels.resmap level-map build\levels
```

## SDL2, Xbyak, DLSS 5 и Reflex

- **SDL2** используется для необязательного top-down игрового окна: стрелки/WASD — перемещение, `E` — действие, `H` — подсказка. Если CMake не находит SDL2, автоматически остаётся консольный режим (`--console`).
- **Xbyak** синхронизируется только через `xer_sync_dev`; при наличии `third_party\xbyak` CMake включает runtime JIT-probe.
- **DLSS 5** и **NVIDIA Reflex** являются лицензируемыми NVIDIA SDK и не распространяются в репозитории. В код добавлена граница интеграции и runtime detection: `NVIDIA_DLSS_SDK`/`NVIDIA_NGX_SDK` + `nvngx_dlss.dll`, `NVIDIA_REFLEX_SDK` + `NvAPI64.dll`.
- Fallback upscale shader (`oe_upscale_fallback_ps.hlsl`) позволяет игре работать без NVIDIA upscaling.

## Структура

```text
game/office_engineer_2027/
  assets/scripts/     C++ ABI-скрипты трёх заданий
  assets/shaders/     HLSL mesh/upscale shaders
  assets/textures/    генерируемые PNG
  blender/            Blender Python pipeline
  src/                игровая логика, ресурсы, feature probes
  tools/              PowerShell/Python build pipeline
  config_features.json
```

## Следующий технический этап

Сейчас выполнен каркас, логика обучения и SDL2 top-down прототип. Для полноценной 3D-версии следующий PR должен добавить DirectX 12 renderer, загрузку `vlevels.resmap` в сцену и привязку entity-маркеров к 3D-взаимодействиям; extraction+`LoadLibrary` для DLL из `scripts.res` уже реализованы в `src\script_host.cc`.
