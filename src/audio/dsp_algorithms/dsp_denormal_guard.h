#pragma once

// Scoped flush-to-zero / denormals-are-zero guard.
//
// Recursive audio structures (IIR filters, feedback delay networks,
// envelope followers) decay exponentially toward zero and inevitably
// produce subnormal floats. Arithmetic on subnormals is up to ~100x
// slower on x86 — a reverb tail ringing at -700 dB can silently turn a
// cheap process loop into the most expensive one in the graph. The
// x86 MXCSR register offers FTZ (flush subnormal results to zero) and
// DAZ (treat subnormal inputs as zero); both are per-thread settings,
// so the guard saves the state it found and restores it on every exit
// path. The mode must never leak into host or library code that may
// depend on default floating point behavior, hence scoped usage:
//
//   void ProcessBlock(...) {
//       const DenormalGuard guard;
//       // ... audio processing free of subnormal stalls
//   }
//
// On x86-64 SSE2 is baseline, so the MXCSR path always applies there.
// Other architectures keep this as a no-op; ARMv8 flushes via FPCR but
// on this project's targets (Windows x64) only the x86 path matters.

#include <cstring>

#if defined(__SSE__) || defined(_M_X64) || defined(__x86_64__) || \
    defined(_M_IX86)
#include <xmmintrin.h>
#define XER_DSP_DENORMAL_X86 1
#else
#define XER_DSP_DENORMAL_X86 0
#endif

namespace XER::Audio::DSP {

class DenormalGuard {
public:
	DenormalGuard() {
#if XER_DSP_DENORMAL_X86
		old_mxcsr_ = _mm_getcsr();
		// FTZ = bit 15, DAZ = bit 6 of the MXCSR control register.
		_mm_setcsr(old_mxcsr_ | 0x8040);
#endif
	}
	~DenormalGuard() {
#if XER_DSP_DENORMAL_X86
		_mm_setcsr(old_mxcsr_);
#endif
	}
	DenormalGuard(const DenormalGuard&) = delete;
	DenormalGuard& operator=(const DenormalGuard&) = delete;

private:
#if XER_DSP_DENORMAL_X86
	unsigned int old_mxcsr_ = 0;
#endif
};

// Cheap alternative for single recursive state variables when a scoped
// guard is not practical: snapping subnormal-magnitude values to zero.
// Far below the noise floor of any real converter, so the discontinuity
// is inaudible. Prefer DenormalGuard wherever a scope is available —
// it is branch-free and covers every intermediate value, not just the
// state variables this function is manually applied to.
inline float FlushDenormal(float x) {
	// 1.2e-38 is the smallest normal float; anything smaller in
	// magnitude is inaudible (below -740 dBFS) and safe to snap.
	if ((x > 0.0f && x < 1.2e-38f) || (x < 0.0f && x > -1.2e-38f)) {
		return 0.0f;
	}
	return x;
}

inline bool IsDenormal(float x) {
	unsigned int bits = 0;
	static_assert(sizeof(bits) == sizeof(x));
	memcpy(&bits, &x, sizeof(bits));
	return (bits & 0x7F800000u) == 0 && (bits & 0x007FFFFFu) != 0;
}

} // namespace XER::Audio::DSP
