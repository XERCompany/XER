# Умный MVE (Mega Vision Eye)

MVE обрабатывает фото, яркостные плоскости и видеокадры через `XER::MVE`.
Код находится в [src/content/mve](../../../src/content/mve), точка входа C++ —
[VisionEngine](../../../src/content/mve/mve_engine.h).
Для приложения на CMake подключите `target_link_libraries(my_app PRIVATE XER_ContentMve)`.
Для загрузки файлов через `image::ImageLoader` приложению также нужен `XER_Image`.

## Анализ фотографии

```cpp
#include "content/mve/mve_engine.h"
#include "image/core/image_buffer.h"

XER::MVE::VisionAnalysis Analyze(XER::MVE::VisionEngine& engine,
                                 const image::ImageBuffer& decoded) {
    const auto rgba = XER::MVE::FromImageBuffer(decoded);
    XER::MVE::AnalysisOptions options;
    options.qr_limit = 4;
    options.ocr = false;
    return engine.AnalyzePhoto(rgba, options);
}
```

- `quality.valid` показывает, удалось ли прочитать кадр. `quality.Usable()` учитывает
  среднюю яркость, контраст и дисперсию лапласиана. Пороговые значения
  задаются в `options.quality`. Размытие и слабый контраст могут означать
  отсутствие деталей. Порог резкости стоит проверить для своего разрешения.
- `qr_codes` содержит до 8 QR по умолчанию. Допустимо до 16, значение 0
  отключает поиск. `qr` сохраняет первый результат для прежнего API.
  Символы с одинаковым текстом в разных местах считаются разными.
  Поля `inverted` и `mirrored` описывают чтение. Углы привязаны к исходному
  кадру. Сильная перспектива и перекрытие маркеров могут помешать чтению.
- `barcode` содержит лучший результат голосования по строкам и столбцам.
  Поддерживаются EAN-8, EAN-13, UPC-A и Code 128 A/B/C с переключением
  наборов, SHIFT и разделителем FNC1. FNC2–4 не поддерживаются.
  Для Code 39 поддерживается основной алфавит. Необязательная контрольная
  цифра Mod 43 остаётся в тексте. Для ITF-14 проверяется контрольная цифра GTIN.
  Для совместимости UPC-A возвращается с начальным нулём EAN.
  Длина вдоль оси сканирования равна `2 * half_width`, ось задаёт `vertical`.
- `document` содержит четыре угла в порядке TL, TR, BR, BL и оценку уверенности.
  `PrepareDocument` исправляет перспективу. `DocumentMode::Color` сохраняет
  цвет, `Grayscale` даёт оттенки серого, `Binary` применяет локальный порог
  Сауволы. Полученную страницу можно передать в `ExportScanPagePdf` или
  собрать несколько страниц через `ExportScanPdf` в полной сборке XER.

`FromImageBuffer` принимает Gray8, Gray16, RGB8, BGR8, RGBA8, BGRA8, RGBA16 и RGBA32F.
16-битные данные должны иметь порядок байтов платформы. Для RGBA32F используется
плоскость `FloatData()` либо упакованные значения float, ограниченные диапазоном
0–1. Для NV12, NV21, YUV420P и Android YUV_420_888 передайте только плоскость Y
в `CopyLumaPlane(bytes, width, height, row_stride, pixel_stride)`, затем вызовите
`AnalyzeGray`. Оба шага задаются в байтах. `FromYuv422` преобразует чётное
число пикселей YUYV или UYVY в каждой строке по BT.601 limited range.

## Видео и автосъёмка

Используйте один экземпляр движка на поток. При переключении файла или
перемотке вызовите `ResetTracking()`. Открытие и закрытие камеры сбрасывают
состояние автоматически. Для захвата используйте `CameraDeviceInfo::index`
из `EnumerateCameras()`, затем `OpenCamera` и `PumpCamera`. Windows использует
Media Foundation. На Linux нужны заголовки V4L2 и устройство с поддержкой
одноплоскостного потока MMAP в YUYV или UYVY. Индекс соответствует N в
`/dev/videoN`. При отсутствии нового кадра Linux возвращает невалидный кадр
без ошибки. Внешний источник может передавать кадры на любой платформе.

```cpp
#include "content/mve/mve_engine.h"
#include <utility>

XER::MVE::RgbaImage NextPage(XER::MVE::VisionEngine& engine, XER::MVE::RgbaImage image) {
    XER::MVE::LiveOptions options;
    options.analysis.qr_limit = 2;
    options.analysis.barcode = true;
    options.capture.stable_frames = 4;
    auto frame = engine.ProcessFrame(std::move(image), options);
    if (!frame.valid || !frame.capture.should_capture) return {};
    return XER::MVE::PrepareDocument(frame.image, frame.document, XER::MVE::DocumentMode::Binary);
}
```

По умолчанию видеорежим пропускает QR, штрихкоды и OCR. Для меток поверх
кадра вызовите `DrawOverlays(frame)` после извлечения страницы. Движок подаёт
сигнал `should_capture` один раз после четырёх пригодных кадров с уверенностью
от 0,6 и смещением каждого угла в пределах 1,5% диагонали от начала серии.
Потеря документа, изменение размера кадра или выход за допуск запускают новую
серию. Сохранением управляет приложение. Для чёрно-белых потоков можно
использовать отдельный `DocumentCapture::Update` после `AnalyzeGray`.

При загруженном детекторе объектов `ProcessFrame` и `PumpCamera` заполняют
`track_id` и `track_hits` у первых 256 объектов после NMS. Трекер сравнивает
рамки одного класса по IoU с учётом скорости, сохраняет состояние до трёх
пропущенных кадров и возвращает только видимые объекты. Счётчик учитывает
только успешные наблюдения. При быстром движении или перекрытии объектов
идентификаторы могут меняться. Смена разрешения, загрузка детектора,
`ResetTracking()` и `LiveOptions::track_objects = false` сбрасывают привязки.
При анализе одного фото оба поля равны нулю.

## Модели ONNX

Загрузка моделей выполняется локально через `XER::AI::Onnx::Session`.
Без моделей остаются доступны сканирование, обработка документов и оценка
качества. Проверяйте результат `Load*` и строку ошибки. При анализе поля
`objects_enabled`, `faces_enabled` и `ocr_enabled` показывают, какие этапы
запущены. Ошибки возвращаются в `object_error`, `face_error`, `ocr.error`.

Для `LoadObjectDetector` нужен квадратный вход RGB NCHW с нормализацией
0–1. При `input_size = 0` размер берётся из статической формы входа, для
динамической выбран 640. Задайте `options.detector.layout` по форме выхода.
Координаты должны быть в пикселях входа модели. Передайте свои имена классов
через `options.detector.labels`, иначе используется COCO.

| DetectionLayout | Выход | Порядок данных |
| --- | --- | --- |
| ChannelsFirst | [1, 4+C, N] | Центр, размеры и оценки классов YOLOv8 |
| Rows | [1, N, 4+C] | Те же данные по строкам |
| Objectness | [1, N, 5+C] | YOLOv5 с отдельной вероятностью объекта |
| Xyxy | [1, N, 6] или [N, 6] | x0, y0, x1, y1, оценка, индекс класса |

Для экспорта YOLOv9 со встроенным NMS форма `[N,6]` распознаётся автоматически
при стандартных настройках. При `N=0` результат пустой без ошибки. Для выхода
`[1,N,6]` укажите `DetectionLayout::Xyxy` явно, чтобы отличить его от других
форматов с шестью каналами.

`LoadFaceDetector` принимает SCRFD с шагами 8, 16 и 32, одним или двумя
якорями и шестью либо девятью выходами. При наличии выходов ключевых точек
сохраняются пять ориентиров. `LoadOcr(detector, recognizer, dictionary, &error)`
подключает DB-детектор и CTC со словарём UTF-8 по одному символу на строку.
Поддерживаются словари с BOM и CRLF, а также дополнительный класс пробела.
При фиксированных размерах входа MVE использует размеры из модели и дополняет
короткие строки справа нулями. Для динамической формы высота строки по умолчанию
равна 48 пикселям, ширина ограничена 320 пикселями. Замена комплекта моделей
происходит только при успешной загрузке всех трёх файлов.

### Чтение документов

Для распознавания без остальных детекторов используйте `engine.ReadText(image)`.
У DB-детектора область на карте вероятностей обычно меньше строки текста.
MVE подбирает для неё повёрнутый прямоугольник минимальной площади и расширяет
его перед чтением. Максимум за один вызов — 1000 областей. Превышение лимита
возвращает ошибку вместе с уже распознанными фрагментами.

```cpp
auto page = XER::MVE::PrepareDocument(image, quad);
auto result = engine.ReadText(page);
if (result.error.empty()) {
    auto layout = result.Layout(0.6f);
    // layout.text — строки с переводом строки между ними.
    // layout.rows[i].regions — индексы фрагментов в result.lines.
}
```

`Layout` отбирает фрагменты по минимальной оценке CTC, группирует близкие
по высоте центры и читает строки сверху вниз, внутри строки слева направо.
Оценки зависят от модели. Для строк вида `Order: 123456` или `N=10`
заполняются `key` и `value`. Эта эвристика рассчитана на простые формы.
Проверяйте значения по исходным рамкам, особенно на многоколоночных страницах.
Координаты относятся к изображению, переданному в `ReadText`. Для результатов
`AnalyzePhoto` можно так же использовать `analysis.ocr.Layout()`.

## Обработка изображений, глубина и визуальный поиск

Для каждой задачи откройте совместимую локальную модель через
[`OpenImageModel`](../../../src/content/mve/mve_image_model.h). Она использует
настройки ускорения движка. Провайдер и причины отказов доступны через
`model->Providers()`. Веса поставляет приложение. Используйте отдельный
экземпляр модели на поток и повторно применяйте его к серии кадров.

Вход один, float32 RGB `[1,3,H,W]`, до 4096 пикселей по каждой стороне.
Каналы вычисляются как `(RGB / 255 - mean) / stddev`. По умолчанию
`mean = {0,0,0}`, `stddev = {1,1,1}`. Для фиксированного размера MVE
масштабирует изображение без сохранения пропорций, кроме режима улучшения.
Для динамических осей используются размеры изображения или фрагмента.
В `ImageModelOptions::output` можно указать имя выхода вместо первого float32.

| Метод | Выход модели | Результат |
| --- | --- | --- |
| `Enhance` | RGB `[1,3,sH,sW]`, значения 0–1 | RGBA с исходной прозрачностью, целый масштаб от 1 до 4, до 64 Мп |
| `Segment` | `[1,C,H,W]`, до 256 каналов | Маска размера исходника. При C=1 порог 0,5 даёт 0 или 255, при C>1 берётся индекс класса с наибольшей оценкой |
| `Depth` | `[H,W]`, `[1,H,W]` или `[1,1,H,W]` | Карта float в разрешении и единицах модели. Относительная глубина не задаёт расстояние в метрах |
| `Embed` | `[D]` или `[1,D]` | Вектор единичной длины до 65 536 элементов |

`Enhance` обрабатывает изображение фрагментами, по умолчанию 512×512
для динамического входа. Размер фиксированного входа берётся из модели.
Каждый фрагмент получает контекст по 16 пикселей с каждой стороны.
Значения за пределами фото повторяют крайние пиксели. Контекст отбрасывается
перед сборкой результата. Для маленьких входов задайте меньший отступ.
При ошибке методы возвращают пустой результат и заполняют строку ошибки.

```cpp
#include "content/mve/mve_engine.h"

std::vector<XER::MVE::ImageMatch> FindSimilar(
        XER::MVE::ImageModel& encoder, const XER::MVE::RgbaImage& image,
        const std::vector<std::vector<float>>& gallery, std::string& error) {
    auto query = encoder.Embed(image, &error);
    if (query.empty()) return {};
    return XER::MVE::SearchImages(query, gallery, 5);
}
```

Создайте `encoder` вызовом `engine.OpenImageModel(path, {}, &error)` и проверьте
указатель. Для галереи применяйте ту же модель и нормализацию. Поиск возвращает
индексы и косинусное сходство по убыванию. Нулевые, нечисловые и несовместимые
по размеру векторы пропускаются.

### Примеры совместимых экспортов

Для входов переменного размера соблюдайте требования конкретной сети.
Следующие варианты проверялись на CPU с ONNX Runtime. Это проверка форм
данных и выполнения, качество на целевом наборе изображений оценивайте отдельно.
Перед распространением проверьте лицензии самих моделей.

| Модель | Параметры для проверки |
| --- | --- |
| [YOLOv9-C](https://huggingface.co/Xenova/yolov9-c) | `model_quantized.onnx`, `LoadObjectDetector`, вход 640×640, выход `[N,6]` |
| [Swin2SR](https://huggingface.co/Xenova/swin2SR-lightweight-x2-64) | `model.onnx`, `Enhance(image, &error, 64, 8)`, увеличение вдвое |
| [MODNet](https://huggingface.co/Xenova/modnet) | `model_quantized.onnx`, 512×256, mean и stddev по 0,5, `Segment` для пороговой маски |
| [CLIP ViT-B/32](https://huggingface.co/Xenova/clip-vit-base-patch32) | `vision_model_quantized.onnx`, 224×224, выход `image_embeds`, mean (0.48145466, 0.4578275, 0.40821073), stddev (0.26862954, 0.26130258, 0.27577711) |
| [Depth Anything V2 Small](https://huggingface.co/onnx-community/depth-anything-v2-small) | `model_quantized.onnx`, 518×518, mean (0.485, 0.456, 0.406), stddev (0.229, 0.224, 0.225) |

## Ускорение моделей и обработки кадров

Через `tools/build-deps/onnxruntime` можно отдельно установить официальный
пакет ONNX Runtime для Windows x64 или Linux x64 в `third_party/prefix`.
Выберите один вариант для сборки. `cuda` использует пакет GPU для NVIDIA,
`directml` — пакет DirectML для Windows, `cpu` — пакет для процессора.
Для CUDA EP нужны совместимые CUDA 12 и cuDNN 9, для DirectML — DirectX 12.
Пакеты поставляются отдельно. Для смены варианта заново сконфигурируйте
приложение в новом каталоге сборки. Модели в пакет не входят.

```sh
cmake -S tools/build-deps/onnxruntime -B out/ort -DXER_ORT_VARIANT=directml
cmake --build out/ort --target onnxruntime
cmake -S tests/mve -B out/mve-ort -DXER_MVE_TEST_ORT=ON -DCMAKE_BUILD_TYPE=Release
cmake --build out/mve-ort --config Release
ctest --test-dir out/mve-ort -C Release --output-on-failure
```

```cpp
#include "content/mve/mve_engine.h"

void LoadModel(const std::string& path) {
    using namespace XER::MVE;
    InferenceOptions options;
    options.provider = InferenceProvider::Auto;
    options.device_id = 0;
    options.allow_cpu_fallback = true;
    VisionEngine engine(options);
    std::string error;
    if (!engine.LoadObjectDetector(path, &error)) return;
    const auto report = engine.Providers().objects;
    // report.selected — основной провайдер. report.failures — причины отказов.
}
```

В режиме `Auto` движок по очереди пробует CUDA, DirectML и CPU.
Явный выбор `Cuda` или `DirectML` исключает второй GPU-провайдер.
`allow_cpu_fallback = false` запрещает как отдельную повторную загрузку на CPU,
так и назначение узлов графа CPU-провайдеру в ускоренной сессии.
Настройки действуют на все модели одного экземпляра движка. У каждого детектора,
сетей OCR, сетки лица и оценки возраста собственный отчёт. При разрешённом
резервном режиме часть операций может выполняться на CPU. После успешной
загрузки ошибки выполнения графа передаются приложению без повторного запуска.

Для проверки на машине с GPU передайте тестовой сборке
`-DXER_MVE_REQUIRE_PROVIDER=CUDA` или `-DXER_MVE_REQUIRE_PROVIDER=DirectML`
вместе с `-DXER_MVE_TEST_ORT=ON`. Контрольный граф ReLU должен выполниться
без резервного CPU. Тесты создают графы во временной папке с помощью Python 3.
Установка Python-пакетов и загрузка весов не требуются.

Для собственных CUDA-ядер масштабирования, коррекции перспективы и восстановления
изображений используйте `-DENABLE_CUDA=ON` и CUDA Toolkit с NVCC.
Эти операции не зависят от выбранного провайдера ONNX. При отсутствии компилятора
или устройства сохраняется путь обработки на CPU.
Документация Microsoft описывает требования
[CUDA](https://onnxruntime.ai/docs/execution-providers/CUDA-ExecutionProvider.html)
и [DirectML](https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html).

## Android и JNI

[Каталог операций](../../../src/jni/xer_catalog_api.cc) использует модуль
`mve`. Старые `qrDecode`, `scanPhoto`, `scanGray` возвращают отдельный QR.
Новые методы Java доступны в [XerVision](../../../tools/native/common-android/src/main/java/com/xer/nativesdk/XerVision.java).

| Операция | Аргументы | Результат |
| --- | --- | --- |
| analyzePhoto | inputPath или path | width, height, quality, qrCodes, barcode, document |
| analyzeGray | pixelsBase64, width, height, необязательные rowStride и pixelStride | Те же поля для плоскости Y |
| scanDocument | inputPath, необязательные outputPath, mode и quality | valid, confidence, corners и данные сохранённой страницы |
| capabilities | Пустой объект | Доступные режимы, форматы и предел числа QR |

Для обоих методов анализа в JSON можно задать `qrLimit` от 0 до 16,
`barcode` и `document`. Java-метод `analyzeGray` передаёт массив байтов
напрямую. Для камеры `XerVision.CameraStream` принимает прямой
буфер яркости и в режиме документа хранит состояние автосъёмки на потоке анализа.
Мобильный JNI обрабатывает кадры без настольных GPU-провайдеров. Методы C++ с моделями требуют полной
сборки. Если лист не найден, `scanDocument` возвращает `valid=false`
и не записывает файл. Без `outputPath` возвращается только геометрия.

```java
JSONObject analysis = XerVision.analyzeGray(yPlane, width, height, rowStride, pixelStride);
JSONObject page = XerVision.scanDocument(inputPath, outputPath, "binary");
```

## Проверка

Запуск из корня XER с компилятором C++23 и CMake 3.21+.

```sh
cmake -S tests/mve -B out/build/mve -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/build/mve
ctest --test-dir out/build/mve --output-on-failure
```

Отдельный тест использует исходники MVE и XER ONNX Session без ONNX Runtime.
Он проверяет декодирование тензоров на контрольных данных. Для проверки
инференса, захвата и CUDA нужны соответствующие модели и оборудование.
В общей сборке с `BUILD_TESTING=ON` доступен тот же тест `XER_Mve_Smoke`.

## Материалы

Реализация использует API XER без внешней зависимости от OpenCV и ZXing.
Для сверки алгоритмов и форматов использованы следующие материалы.

- [ZXing, поиск нескольких QR](https://github.com/zxing/zxing/blob/master/core/src/main/java/com/google/zxing/multi/qrcode/detector/MultiFinderPatternFinder.java), [EAN-8](https://github.com/zxing/zxing/blob/master/core/src/main/java/com/google/zxing/oned/EAN8Reader.java), [Code 128](https://github.com/zxing/zxing/blob/master/core/src/main/java/com/google/zxing/oned/Code128Reader.java)
- [Википедия, Code 128](https://en.wikipedia.org/wiki/Code_128), [EAN-8](https://en.wikipedia.org/wiki/EAN-8), [QR](https://en.wikipedia.org/wiki/QR_code) и [метод Оцу](https://en.wikipedia.org/wiki/Otsu%27s_method)
- [scikit-image, порог Сауволы](https://github.com/scikit-image/scikit-image/blob/v0.25.2/skimage/filters/thresholding.py)
- [YOLOv5](https://github.com/ultralytics/yolov5/blob/master/utils/general.py), [Ultralytics, форматы результатов](https://github.com/ultralytics/ultralytics/blob/main/ultralytics/utils/nms.py), [InsightFace, декодирование ориентиров](https://github.com/deepinsight/insightface/blob/master/python-package/insightface/model_zoo/retinaface.py)
- [PaddleOCR, постобработка DB](https://github.com/PaddlePaddle/PaddleOCR/blob/main/ppocr/postprocess/db_postprocess.py), [RapidOCR с моделями PP-OCRv4](https://pypi.org/project/rapidocr-onnxruntime/1.4.4/)
- [Документация ядра Linux по потоковой передаче V4L2](https://docs.kernel.org/userspace-api/media/v4l/mmap.html)
