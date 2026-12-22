# MVE development plan

This plan tracks [Smart MVE](mve.md) work in XER. Stage names describe
priorities. They do not change the native SDK version. Keep models local,
use the XER ONNX session and support CUDA and DirectML without OpenCV.
Every stage needs tests, English API documentation and a CPU path for CI.

## Desktop monitoring

| Work | Initial implementation | Remaining validation and development |
| --- | --- | --- |
| 21. NSFW filter | Local two-class ViT, adjustable cutoff, suppressed preview on errors | Calibrate on a representative, legally obtained evaluation set and measure false positives and misses |
| 22. XER AsyncIO for CCTV | One pending frame per stream, sequence numbers, dropped-frame counters, motion and object tracking | Test several concurrent physical sources, disconnect recovery and long-running memory use |
| 23. AI Security.exe | Windows camera and test pattern, local model selection, live preview, overlays and monitoring controls | Add multi-camera layouts, optional network inputs and event review |
| 24. XER UI style and rendering | Share image fitting, correct Direct2D source units, software clipping, font styles, cache eviction and theme invalidation | Audit remaining widgets and style inheritance, compare screenshots across Direct2D, Vulkan and software at multiple DPIs, verify keyboard and high-contrast operation |

See the [monitor guide](../../../tools/AI_Security/README.md) for setup and
the distinction between a configured provider and verified GPU execution.

## Search and performance

- **6. Persistent gallery.** Store versioned vectors, metadata and checkpoint identity in XER SQLite. Test interrupted updates and incompatible checkpoints.
- **7. Nearest neighbors.** Compare HNSW recall and latency against exact cosine ranking on the same gallery.
- **8. Duplicates.** Use perceptual hashes for near-identical images and CLIP for related scenes. Keep deletion under user control.
- **9. Hybrid search.** Combine OCR, metadata, object labels and CLIP matches with source-specific scoring.
- **19. GPU throughput.** Measure preprocessing, inference and transfer times before adding reusable buffers, I/O binding and compatible FP16 or INT8 exports.

## Scene understanding

- **2. Text-guided detection** with a compatible Grounding DINO export.
- **3. Interactive masks** from points or boxes using a SAM 2 encoder and decoder.
- **4. Multilingual search** with matching text tokenizers and language-specific evaluation.
- **5. Scene descriptions** with region grounding and a compatible Florence-2 export.
- **10. Automatic albums** that retain original image IDs and allow manual corrections.

## Documents and codes

- **11. Structured documents** with field values, confidence and source boxes.
- **12. Tables** with row and column reconstruction, merged cells and CSV export.
- **13. Handwriting** with a separate TrOCR model and language-specific tests.
- **14. Book capture** with page dewarping, shadow compensation and glare detection.
- **15. Codes** including Data Matrix, GS1 DataMatrix, Aztec, PDF417, Micro QR and multiple linear codes per frame.

## Video and mobile

- **1. Visual questions** with answers tied to image evidence.
- **16. Tracking** with Kalman prediction and a second association pass for low-score detections.
- **17. Pose and gestures** with temporal smoothing and explicit confidence thresholds.
- **18. Video search** with FFmpeg timestamps, scene changes and local event indexing.
- **20. Android SDK** with optional model packages for OCR, classification, segmentation and search.
