#pragma once

// GF(256) arithmetic and Reed-Solomon error correction for QR codes.
// Ported algorithms: Berlekamp-Massey for the error locator polynomial,
// Chien search for roots, Forney magnitudes — the classic quirc/zxing chain.

#include <cstdint>
#include <vector>

namespace XER::MVE {

struct GaloisField256 {
    // QR uses the primitive polynomial x^8 + x^4 + x^3 + x^2 + 1 (0x11D).
    uint8_t exp_table[512]{};
    uint8_t log_table[256]{};

    GaloisField256();

    uint8_t Multiply(uint8_t a, uint8_t b) const;
    uint8_t Divide(uint8_t a, uint8_t b) const;
    uint8_t Exp(int e) const { return exp_table[static_cast<size_t>(e) % 255]; }
    uint8_t Log(uint8_t v) const { return log_table[v]; }
};

// Correct a Reed-Solomon block in place. `data` holds `block_size` bytes of
// which the last `ecc_bytes` are parity. Returns true when the block was
// correctable (including already-correct); false when uncorrectable.
bool ReedSolomonCorrect(const GaloisField256& gf, uint8_t* data, int block_size, int ecc_bytes);

}  // namespace XER::MVE
