#pragma once

// Lambert W function, principal branch W0, for x >= 0.
//
// W(x) is the inverse of f(w) = w·e^w. In audio DSP it is the exact
// closed-form solver for one-port semiconductor nonlinearities in the
// wave digital domain (Bernardini/Werner/Sarti/Smith 2016): the diode
// clipper wave mapping is expressible in W rather than iterated by
// Newton-Raphson per sample.
//
// Only the positive real axis is needed: the diode clipper argument
// (R0·Is)/(nVt) · exp((R0·Is+|a|)/(nVt)) is strictly positive.
// Halley iteration converges cubically; with the initial guess below,
// 2 iterations give float precision, 3 give double.

#include <cmath>

namespace XER::Audio::DSP {

inline float LambertW0(float x) {
	if (x <= 0.0f) return 0.0f;
	// Initial guess: asymptotic log approximation for large x,
	// shifted square-root series for small. The piecewise break at
	// e (~2.718) is standard in the literature.
	float w;
	if (x < 2.7182818284590452f) {
		// Series-type approximation accurate near zero.
		w = x / (1.0f + x * (1.0f + 0.5f * x) / (1.0f + x));
	} else {
		const float l = std::log(x);
		w = l - std::log(l) + std::log(l) / l;
	}
	// Halley steps: w <- w - (we^w - x) / (e^w(w+1) - (w+2)(we^w - x)/(2w+2))
	for (int i = 0; i < 3; ++i) {
		const float ew = std::exp(w);
		const float wew = w * ew - x;
		const float denom = ew * (w + 1.0f) - (w + 2.0f) * wew / (2.0f * w + 2.0f);
		w -= wew / denom;
	}
	return w;
}

} // namespace XER::Audio::DSP
