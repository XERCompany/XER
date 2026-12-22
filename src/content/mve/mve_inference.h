#pragma once

#include "../ai/onnx_session/onnx_session.h"

namespace XER::MVE {

// Per-engine inference configuration. CUDA image kernels are independent.
using InferenceOptions = AI::Onnx::ProviderOptions;
using InferenceProvider = AI::Onnx::Provider;
using ProviderReport = AI::Onnx::ProviderReport;

struct ModelProviders {
    ProviderReport objects, faces, mesh, age, text_detector, text_recognizer;
    ProviderReport caption_encoder, caption_decoder, nsfw;
};

}  // namespace XER::MVE
