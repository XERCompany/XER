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
| Xyxy | [1, N, 6] | x0, y0, x1, y1, оценка, индекс класса |

`LoadFaceDetector` принимает SCRFD с шагами 8, 16 и 32, одним или двумя
якорями и шестью либо девятью выходами. При наличии выходов ключевых точек
сохраняются пять ориентиров. `LoadOcr(detector, recognizer, dictionary, &error)`
подключает DB-детектор, распознавание строк высотой 48 с переменной шириной
и CTC со словарём UTF-8 по одному символу на строку. Замена комплекта моделей
происходит только при успешной загрузке всех трёх файлов.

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
напрямую. В JNI выполняется анализ одного кадра без нейросетей и без
хранения состояния между вызовами. Методы C++ с моделями требуют полной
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
- [scikit-image, порог Сауволы](https://github.com/scikit-image/scikit-image/blob/v0.25.2/skimage/filters/thresholding.py), [OpenCV, бинаризация](https://github.com/opencv/opencv/blob/5.x/modules/imgproc/src/thresh.cpp)
- [YOLOv5](https://github.com/ultralytics/yolov5/blob/master/utils/general.py), [Ultralytics, форматы результатов](https://github.com/ultralytics/ultralytics/blob/main/ultralytics/utils/nms.py), [InsightFace, декодирование ориентиров](https://github.com/deepinsight/insightface/blob/master/python-package/insightface/model_zoo/retinaface.py)
- [Документация ядра Linux по потоковой передаче V4L2](https://docs.kernel.org/userspace-api/media/v4l/mmap.html)
