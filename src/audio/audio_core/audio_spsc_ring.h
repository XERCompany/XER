#pragma once

// Lock-free single-producer/single-consumer ring buffer for float
// audio — the standard RT-safe handoff between a realtime audio thread
// and exactly one other thread (file streaming, network receive, UI
// metering tap).
//
// The design constraints, distilled from Ross Bencina's realtime rules
// and the PortAudio/ring-buffer literature:
//
//   * Exactly one thread may call Write, exactly one thread may call
//     Read. Anything else is a data race; use the mutex-based
//     AudioFIFOQueue for multi-party access.
//   * Indices are monotonically increasing size_t wrapped by mask —
//     never reset, so no compare-exchange is needed and both sides see
//     a consistent snapshot with only acquire/release ordering.
//   * Capacity is a power of two minus one usable slot: one slot is
//     always kept empty so full and empty are distinguishable without
//     a counter.
//   * No allocation, no locking, no syscalls in either direction.
//
// Overflow policy: Write drops input it cannot fit (returns the count
// actually written) — the correct RT behavior, since blocking the
// audio thread is worse than a dropout.

#include <atomic>
#include <cstddef>
#include <cstring>
#include <vector>

namespace XER::Audio::Core {

class SpscRingBuffer {
public:
	// capacity_power_of_two is the ring's total slots; usable capacity
	// is one less. Clamped to [64, 1<<22].
	explicit SpscRingBuffer(size_t capacity_power_of_two)
		: mask_(RoundUpPow2(capacity_power_of_two) - 1),
		  buffer_(mask_ + 1, 0.0f) {}

	// ---- producer thread only ----

	size_t WriteAvailable() const {
		const size_t w = write_pos_.load(std::memory_order_relaxed);
		const size_t r = read_pos_.load(std::memory_order_acquire);
		// One slot stays empty to disambiguate full from empty.
		return (mask_ + 1) - (w - r) - 1;
	}

	size_t Write(const float* data, size_t count) {
		const size_t w = write_pos_.load(std::memory_order_relaxed);
		const size_t avail = WriteAvailable();
		const size_t n = count < avail ? count : avail;
		for (size_t i = 0; i < n; ++i) {
			buffer_[(w + i) & mask_] = data[i];
		}
		write_pos_.store(w + n, std::memory_order_release);
		return n;
	}

	// ---- consumer thread only ----

	size_t ReadAvailable() const {
		const size_t w = write_pos_.load(std::memory_order_acquire);
		const size_t r = read_pos_.load(std::memory_order_relaxed);
		return w - r;
	}

	size_t Read(float* data, size_t count) {
		const size_t r = read_pos_.load(std::memory_order_relaxed);
		const size_t avail = ReadAvailable();
		const size_t n = count < avail ? count : avail;
		for (size_t i = 0; i < n; ++i) {
			data[i] = buffer_[(r + i) & mask_];
		}
		read_pos_.store(r + n, std::memory_order_release);
		return n;
	}

	// Peek without consuming — for metering taps and lookahead.
	size_t Peek(float* data, size_t count) const {
		const size_t r = read_pos_.load(std::memory_order_relaxed);
		const size_t avail = ReadAvailable();
		const size_t n = count < avail ? count : avail;
		for (size_t i = 0; i < n; ++i) {
			data[i] = buffer_[(r + i) & mask_];
		}
		return n;
	}

	size_t Capacity() const { return mask_; }  // usable slots

private:
	static size_t RoundUpPow2(size_t n) {
		size_t p = 64;
		const size_t maxp = size_t{1} << 22;
		while (p < n && p < maxp) p <<= 1;
		return p;
	}

	const size_t mask_;
	std::vector<float> buffer_;
	// Monotonic indices; the mask makes them circular. Keeping them
	// ever-increasing means full/empty disambiguation is pure
	// arithmetic and there is no wraparound race to solve.
	alignas(64) std::atomic<size_t> write_pos_{0};
	alignas(64) std::atomic<size_t> read_pos_{0};
};

} // namespace XER::Audio::Core
