#pragma once

// Classical image preprocessing for MVE: blurring, gradients, edge detection,
// thresholding, morphology. Everything is hand-written (no OpenCV) per the
// project constraint that only AI inference may use external libraries.

#include "mve_image.h"

namespace XER::MVE {

// Separable gaussian blur. sigma <= 0 returns a copy.
GrayImage GaussianBlur(const GrayImage& src, float sigma);

// Sobel gradient magnitude (0-255 clamped) and optionally direction.
GrayImage SobelMagnitude(const GrayImage& src);
// Raw float gradients; gx/gy must be pre-sized or empty (allocated here).
void SobelGradients(const GrayImage& src, FloatImage& gx, FloatImage& gy);

// Canny edge detector: gaussian prefilter, non-maximum suppression along the
// gradient direction, hysteresis linking between low/high thresholds.
// Output is binary (255 = edge).
GrayImage CannyEdges(const GrayImage& src, float low_thresh = 40.0f, float high_thresh = 100.0f);

// Otsu's global threshold. Returns the chosen threshold in [0,255].
int OtsuThreshold(const GrayImage& src);
// Binary image using Otsu's threshold.
GrayImage BinarizeOtsu(const GrayImage& src);
// Binary image with explicit threshold; pixels >= threshold become 255.
GrayImage Binarize(const GrayImage& src, int threshold);

// Adaptive mean threshold via integral image: pixel is foreground when it is
// darker than the local mean minus bias. Window is (2*radius+1)^2.
GrayImage AdaptiveThreshold(const GrayImage& src, int radius, float bias);

// Binary morphology on 0/255 images with a 3x3 structuring element.
GrayImage Dilate(const GrayImage& src, int iterations = 1);
GrayImage Erode(const GrayImage& src, int iterations = 1);
GrayImage MorphClose(const GrayImage& src, int iterations = 1);
GrayImage MorphOpen(const GrayImage& src, int iterations = 1);

// Hybrid block binarization (zxing-style): per-block local mean where the
// block has dynamic range, global Otsu threshold where uniform. Avoids the
// adaptive-threshold failure mode that erases uniform dark regions.
GrayImage HybridBinarize(const GrayImage& src, int block = 8);

}  // namespace XER::MVE
