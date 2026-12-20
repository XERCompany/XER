#include "xer_hypecore.h"

#if XER_PLATFORM_HYPEAI

namespace xer::hypecore {
namespace {

// Raw gate invocation: eax = op, rdx/rcx = 64-bit arguments (the gate
// marshal passes full-width registers, user pointers are 64-bit).
inline std::uint64_t Gate(std::uint32_t op, std::uint64_t arg1,
                          std::uint64_t arg2) noexcept {
    std::uint64_t result;
    asm volatile("int $0xF0"
                 : "=a"(result)
                 : "a"(op), "d"(arg1), "c"(arg2)
                 : "memory");
    return result;
}

}  // namespace

std::size_t ConsoleWrite(const void* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0) return 0;
    return static_cast<std::size_t>(Gate(
        kChannelWrite, reinterpret_cast<std::uint64_t>(data), size));
}

std::uint64_t UptimeNanos() noexcept { return Gate(kChannelUptime, 0, 0); }

std::uint8_t RandomByte() noexcept {
    return static_cast<std::uint8_t>(Gate(kChannelRandom, 0, 0));
}

std::uint8_t ReadInputByte() noexcept {
    return static_cast<std::uint8_t>(Gate(kChannelGetc, 0, 0));
}

void* AllocPages(std::uint32_t pages) noexcept {
    return reinterpret_cast<void*>(Gate(kChannelAlloc, 0, pages));
}

std::uint32_t FreePages(void* address, std::uint32_t pages) noexcept {
    return static_cast<std::uint32_t>(Gate(
        kChannelFree, reinterpret_cast<std::uint64_t>(address), pages));
}

[[noreturn]] void ExitProcess(std::uint32_t code) noexcept {
    (void)code;  // close takes no arguments in the current ABI
    Gate(kChannelClose, 0, 0);
    for (;;) {
    }
}

}  // namespace xer::hypecore

#else  // host OS implementation (Linux/macOS/Windows): same surface,
       // plain C runtime underneath.

#include <cstdio>
#include <cstdlib>
#include <chrono>

namespace xer::hypecore {

std::size_t ConsoleWrite(const void* data, std::size_t size) noexcept {
    if (data == nullptr || size == 0) return 0;
    return std::fwrite(data, 1, size, stdout);
}

std::uint64_t UptimeNanos() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

std::uint8_t RandomByte() noexcept {
    return static_cast<std::uint8_t>(std::rand() & 0xFF);
}

std::uint8_t ReadInputByte() noexcept {
    const int c = std::getchar();
    return c == EOF ? 0 : static_cast<std::uint8_t>(c);
}

void* AllocPages(std::uint32_t pages) noexcept {
    if (!pages || pages > 16) return nullptr;
    return std::calloc(pages, 4096u);
}

std::uint32_t FreePages(void* address, std::uint32_t pages) noexcept {
    if (!address) return 0;
    std::free(address);
    return pages;
}

[[noreturn]] void ExitProcess(std::uint32_t code) noexcept {
    std::exit(static_cast<int>(code));
}

}  // namespace xer::hypecore

#endif  // XER_PLATFORM_HYPEAI
