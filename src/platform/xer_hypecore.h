#pragma once

// XER <-> HypeAI OS core services bridge.
//
// HypeAI OS has no syscall interface by design: userland programs talk
// to the kernel through the proprietary service gate (int 0xF0) with a
// channel ABI — eax = operation, edx/ecx/rdx args per op. This header
// is the single typed C++ surface XER uses for every host interaction
// when built with XER_HYPEAICORE; on Linux/Windows the same functions
// are implemented over the host C runtime instead, so portable XER
// code never touches the gate directly.

#include <cstddef>
#include <cstdint>

#include "../config.h"

namespace xer::hypecore {

// Channel ABI operation numbers (must match hypeai-os
// kernel/userland/channels.h).
inline constexpr std::uint32_t kChannelClose = 1;
inline constexpr std::uint32_t kChannelPutc = 2;
inline constexpr std::uint32_t kChannelGetc = 3;
inline constexpr std::uint32_t kChannelUptime = 4;
inline constexpr std::uint32_t kChannelRandom = 5;
inline constexpr std::uint32_t kChannelWrite = 6;
inline constexpr std::uint32_t kChannelAlloc = 7;
inline constexpr std::uint32_t kChannelFree = 8;

// Writes bytes to the kernel debug console. Returns bytes written.
std::size_t ConsoleWrite(const void* data, std::size_t size) noexcept;
// Monotonic kernel uptime in nanoseconds.
std::uint64_t UptimeNanos() noexcept;
// One byte of kernel entropy.
std::uint8_t RandomByte() noexcept;
// Reads one input byte (0 when the keyring is empty).
std::uint8_t ReadInputByte() noexcept;
// Allocates `pages` kernel pages (<= 16 per call) of user memory.
// Returns nullptr on failure. Pages are zeroed by the kernel.
void* AllocPages(std::uint32_t pages) noexcept;
// Frees pages previously returned by AllocPages. Returns pages freed.
std::uint32_t FreePages(void* address, std::uint32_t pages) noexcept;
// Ends the process through the channel close operation.
[[noreturn]] void ExitProcess(std::uint32_t code) noexcept;

}  // namespace xer::hypecore
