# AI Security

A Windows x64 monitor for a local camera or a test signal. The app uses the
[XER MVE API](../../docs/wiki/architecture/mve.md), XER AsyncIO and
XER UI. The window uses `Core::Application`, `Core::Window`, `WidgetTree`,
`UiEventBus`, theme tokens and CSS. Buttons, selects, labels, badges,
cards, counters and keyboard focus come from `src/ui`. Only the video
widget paints pixels and detector boxes. Use `XER_UI_RENDERER=software`
to select the CPU renderer. It starts offline. It
does not record footage or upload frames. One window monitors one source.

## Start a session

1. Extract the complete **AI-Security-Windows-x64-DirectML** artifact from
   the [MVE workflow](https://github.com/XERCompany/XER/actions/workflows/mve.yml).
   Keep the DLLs beside `AI Security.exe`. Use a current Windows installation
   with the Microsoft Visual C++ x64 runtime.
2. Choose **Camera source**. Use **Test pattern** to verify the preview and
   motion detector without a webcam. Camera access requires Windows camera
   permissions for desktop apps.
3. Optionally select local ONNX files for **Object detector** and **NSFW
   filter**. Both start off. No weights are bundled. Only load trusted
   models with the contracts below.
4. Select **Auto** to permit CPU fallback. A strict GPU choice can reject
   unsupported graphs or fail when the runtime does not include that
   provider. The published package uses DirectML. Build with the CUDA
   distribution for NVIDIA systems.
5. Choose **Start monitoring**. The provider field shows the selected
   primary provider for each active model. **Motion only** means no model
   is active. Stop monitoring to change models or input. Tab moves focus,
   Enter or Space activates a control, and Escape stops the stream.

The counters show analyzed, skipped and hidden frames, plus analysis time
for the most recent frame. Under load, only the newest waiting frame is
retained. A skipped frame is never displayed. Motion compares 64×36 luma
samples across processed frames. Sudden lighting changes can trigger it.
Tracking IDs last only within a stream and can change after occlusion.

## Models

- For object detection, use the tested [YOLOv9-C](https://huggingface.co/Xenova/yolov9-c)
  `onnx/model_quantized.onnx` export. Boxes and labels use source coordinates.
- For the optional filter, use [NSFW image detection ONNX](https://huggingface.co/onnx-community/nsfw_image_detection-ONNX/tree/1ceb3c7fe1e9f3f2507e6df577437f23a9149fd5)
  `onnx/model_quantized.onnx`. Its SHA-256 is
  `d9afb1e057104e6cc8616d174f0f6a8b8b0389c839eea7d5efa4bdf1a77efd27`.
  The model takes RGB at 224×224 with per-channel mean and standard deviation
  of 0.5. The float32 `logits` output must be `[1,2]` in **normal, nsfw**
  order. Confirm the labels in the checkpoint config. Tensor dimensions
  cannot verify the label order. The default cutoff is 0.5 after softmax.

A requested model that cannot load prevents monitoring. With the filter
enabled, a rejected frame or inference error produces no preview pixels.
The classifier can make mistakes in both directions. Test its accuracy
for the intended setting before relying on its output. Check the model
licenses before redistribution.

## Build on Windows

Run these commands in a Visual Studio developer shell from the XER root.
Use separate build directories for different ONNX Runtime distributions.

```powershell
cmake -S tools/build-deps/onnxruntime -B out/ort -DXER_ORT_VARIANT=directml
cmake --build out/ort --config Release --target onnxruntime
cmake -S tests/mve -B out/mve -DXER_MVE_TEST_ORT=ON
cmake --build out/mve --config Release --parallel 3
ctest --test-dir out/mve -C Release --output-on-failure
& ".\out\mve\security\Release\AI Security.exe"
```

For CUDA, set `XER_ORT_VARIANT=cuda` and install the matching CUDA and
cuDNN runtimes. A full XER build exposes target `AI_Security`.
`AI Security.exe --self-test` exercises the test source, asynchronous
analysis, light and dark software rendering at 100%, 150% and 200% scale,
and resource-cache eviction without accessing a camera.
