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

// Local mean and deviation threshold for text on unevenly lit paper.
// The window is clipped at image edges. Black ink is 0, paper is 255.
GrayImage SauvolaThreshold(const GrayImage& src, int radius = 15, float k = 0.2f);

// Binary morphology on 0/255 images with a 3x3 structuring element.
GrayImage Dilate(const GrayImage& src, int iterations = 1);
GrayImage Erode(const GrayImage& src, int iterations = 1);
GrayImage MorphClose(const GrayImage& src, int iterations = 1);
GrayImage MorphOpen(const GrayImage& src, int iterations = 1);

// Hybrid block binarization (zxing-style): per-block local mean where the
// block has dynamic range, global Otsu threshold where uniform. Avoids the
// adaptive-threshold failure mode that erases uniform dark regions.
GrayImage HybridBinarize(const GrayImage& src, int block = 8);

// Shadow removal for photographed documents (DocRes-style classical prior):
// estimate the background by dilating away the text then median-smoothing,
// then divide the image by the background and rescale to paper white.
// radius_text: dilation radius covering the thickest stroke (pixels).
// radius_smooth: median filter radius for background smoothing.
GrayImage Deshadow(const GrayImage& src, int radius_text = 9, int radius_smooth = 25);
RgbaImage Deshadow(const RgbaImage& src, int radius_text = 9, int radius_smooth = 25);

// Median filter (per-channel, square window). Edge-preserving smoother used
// by the deshadow background estimation.
GrayImage MedianFilter(const GrayImage& src, int radius);

}  // namespace XER::MVE
