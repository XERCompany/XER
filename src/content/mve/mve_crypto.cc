#include "config.h"
#include "mve_crypto.h"

#include <array>
#include <cstring>

#if XER_PLATFORM_WINDOWS
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#else
#include <fstream>
#endif

// AES implementation follows FIPS-197 directly; SHA-256 follows FIPS 180-4.
// Both are public specifications implemented here from scratch.

namespace XER::MVE {

namespace {

// ---- SHA-256 ----------------------------------------------------------------

static const uint32_t kSha256K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t Rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

}  // namespace

std::vector<uint8_t> Sha256(const uint8_t* data, size_t len) {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

    std::vector<uint8_t> msg(data, data + len);
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) {
        msg.push_back(0);
    }
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFF));
    }

    for (size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(msg[chunk + i * 4]) << 24) |
                   (static_cast<uint32_t>(msg[chunk + i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(msg[chunk + i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(msg[chunk + i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = Rotr32(w[i - 15], 7) ^ Rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = Rotr32(w[i - 2], 17) ^ Rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = Rotr32(e, 6) ^ Rotr32(e, 11) ^ Rotr32(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + s1 + ch + kSha256K[i] + w[i];
            const uint32_t s0 = Rotr32(a, 2) ^ Rotr32(a, 13) ^ Rotr32(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = s0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::vector<uint8_t> out(32);
    for (int i = 0; i < 8; ++i) {
        out[i * 4] = static_cast<uint8_t>((h[i] >> 24) & 0xFF);
        out[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFF);
        out[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFF);
        out[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFF);
    }
    return out;
}

std::vector<uint8_t> Sha256(const std::vector<uint8_t>& data) {
    return Sha256(data.data(), data.size());
}

std::vector<uint8_t> Pbkdf2Sha256(const std::string& password, const std::vector<uint8_t>& salt,
                                  int iterations, size_t key_len) {
    std::vector<uint8_t> key;
    uint32_t block_index = 1;
    while (key.size() < key_len) {
        // U1 = HMAC(password, salt || INT32_BE(block_index))
        std::vector<uint8_t> msg = salt;
        for (int i = 3; i >= 0; --i) {
            msg.push_back(static_cast<uint8_t>((block_index >> (i * 8)) & 0xFF));
        }
        // HMAC with SHA-256.
        auto hmac = [&](const std::vector<uint8_t>& m) {
            std::vector<uint8_t> k(64, 0);
            std::memcpy(k.data(), password.data(), std::min(password.size(), k.size()));
            std::vector<uint8_t> ipad(64);
            std::vector<uint8_t> opad(64);
            for (size_t i = 0; i < 64; ++i) {
                ipad[i] = k[i] ^ 0x36;
                opad[i] = k[i] ^ 0x5c;
            }
            std::vector<uint8_t> inner = ipad;
            inner.insert(inner.end(), m.begin(), m.end());
            const std::vector<uint8_t> inner_hash = Sha256(inner);
            std::vector<uint8_t> outer = opad;
            outer.insert(outer.end(), inner_hash.begin(), inner_hash.end());
            return Sha256(outer);
        };
        std::vector<uint8_t> u = hmac(msg);
        std::array<uint8_t, 32> t{};
        std::memcpy(t.data(), u.data(), t.size());
        for (int iter = 1; iter < iterations; ++iter) {
            u = hmac(u);
            for (size_t i = 0; i < 32; ++i) {
                t[i] ^= u[i];
            }
        }
        key.insert(key.end(), t.begin(), t.end());
        ++block_index;
    }
    key.resize(key_len);
    return key;
}

namespace {

// ---- AES-256 ------------------------------------------------------------------

static const uint8_t kSbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

static uint8_t InvSbox(uint8_t v) {
    for (int i = 0; i < 256; ++i) {
        if (kSbox[i] == v) {
            return static_cast<uint8_t>(i);
        }
    }
    return 0;
}

// GF(2^8) multiplication by x (xtime) for the mix-columns step.
inline uint8_t Xtime(uint8_t x) {
    return static_cast<uint8_t>((x << 1) ^ ((x & 0x80) ? 0x1B : 0x00));
}

inline uint8_t GfMul(uint8_t a, uint8_t b) {
    uint8_t result = 0;
    while (b) {
        if (b & 1) {
            result ^= a;
        }
        a = Xtime(a);
        b >>= 1;
    }
    return result;
}

void Aes256KeyExpansion(const uint8_t key[32], uint8_t round_keys[240]) {
    std::memcpy(round_keys, key, 32);
    uint8_t rcon = 0x01;
    int bytes = 32;
    while (bytes < 240) {
        uint8_t temp[4];
        std::memcpy(temp, round_keys + bytes - 4, 4);
        if (bytes % 32 == 0) {
            // RotWord + SubWord + Rcon.
            const uint8_t t = temp[0];
            temp[0] = temp[1];
            temp[1] = temp[2];
            temp[2] = temp[3];
            temp[3] = t;
            for (auto& v : temp) {
                v = kSbox[v];
            }
            temp[0] ^= rcon;
            rcon = Xtime(rcon);
        } else if (bytes % 32 == 16) {
            for (auto& v : temp) {
                v = kSbox[v];
            }
        }
        for (int i = 0; i < 4; ++i) {
            round_keys[bytes] = round_keys[bytes - 32] ^ temp[i];
            ++bytes;
        }
    }
}

void AddRoundKey(uint8_t state[16], const uint8_t* rk) {
    for (int i = 0; i < 16; ++i) {
        state[i] ^= rk[i];
    }
}

void SubBytes(uint8_t state[16]) {
    for (int i = 0; i < 16; ++i) {
        state[i] = kSbox[state[i]];
    }
}

void InvSubBytesOp(uint8_t state[16]) {
    for (int i = 0; i < 16; ++i) {
        state[i] = InvSbox(state[i]);
    }
}

void ShiftRows(uint8_t s[16]) {
    // State is column-major: s[row + 4*col]. Row r rotates left by r.
    uint8_t t[16];
    std::memcpy(t, s, 16);
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            s[r + 4 * c] = t[r + 4 * ((c + r) % 4)];
        }
    }
}

void InvShiftRows(uint8_t s[16]) {
    uint8_t t[16];
    std::memcpy(t, s, 16);
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            s[r + 4 * c] = t[r + 4 * ((c - r + 4) % 4)];
        }
    }
}

void MixColumns(uint8_t s[16]) {
    for (int c = 0; c < 4; ++c) {
        uint8_t* col = s + 4 * c;
        const uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        col[0] = GfMul(a0, 2) ^ GfMul(a1, 3) ^ a2 ^ a3;
        col[1] = a0 ^ GfMul(a1, 2) ^ GfMul(a2, 3) ^ a3;
        col[2] = a0 ^ a1 ^ GfMul(a2, 2) ^ GfMul(a3, 3);
        col[3] = GfMul(a0, 3) ^ a1 ^ a2 ^ GfMul(a3, 2);
    }
}

void InvMixColumnsOp(uint8_t s[16]) {
    for (int c = 0; c < 4; ++c) {
        uint8_t* col = s + 4 * c;
        const uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        col[0] = GfMul(a0, 14) ^ GfMul(a1, 11) ^ GfMul(a2, 13) ^ GfMul(a3, 9);
        col[1] = GfMul(a0, 9) ^ GfMul(a1, 14) ^ GfMul(a2, 11) ^ GfMul(a3, 13);
        col[2] = GfMul(a0, 13) ^ GfMul(a1, 9) ^ GfMul(a2, 14) ^ GfMul(a3, 11);
        col[3] = GfMul(a0, 11) ^ GfMul(a1, 13) ^ GfMul(a2, 9) ^ GfMul(a3, 14);
    }
}

}  // namespace

void Aes256EncryptBlock(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]) {
    uint8_t round_keys[240];
    Aes256KeyExpansion(key, round_keys);
    uint8_t state[16];
    std::memcpy(state, in, 16);
    AddRoundKey(state, round_keys);
    for (int round = 1; round < 14; ++round) {
        SubBytes(state);
        ShiftRows(state);
        MixColumns(state);
        AddRoundKey(state, round_keys + round * 16);
    }
    SubBytes(state);
    ShiftRows(state);
    AddRoundKey(state, round_keys + 14 * 16);
    std::memcpy(out, state, 16);
}

void Aes256DecryptBlock(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]) {
    uint8_t round_keys[240];
    Aes256KeyExpansion(key, round_keys);
    uint8_t state[16];
    std::memcpy(state, in, 16);
    AddRoundKey(state, round_keys + 14 * 16);
    for (int round = 13; round >= 1; --round) {
        InvShiftRows(state);
        InvSubBytesOp(state);
        AddRoundKey(state, round_keys + round * 16);
        InvMixColumnsOp(state);
    }
    InvShiftRows(state);
    InvSubBytesOp(state);
    AddRoundKey(state, round_keys);
    std::memcpy(out, state, 16);
}

std::vector<uint8_t> Aes256CbcEncrypt(const uint8_t key[32], const uint8_t iv[16],
                                      const std::vector<uint8_t>& plaintext) {
    std::vector<uint8_t> padded = plaintext;
    const size_t pad = 16 - (plaintext.size() % 16);
    for (size_t i = 0; i < pad; ++i) {
        padded.push_back(static_cast<uint8_t>(pad));
    }
    std::vector<uint8_t> out(padded.size());
    uint8_t prev[16];
    std::memcpy(prev, iv, 16);
    for (size_t block = 0; block < padded.size(); block += 16) {
        uint8_t input[16];
        for (int i = 0; i < 16; ++i) {
            input[i] = padded[block + i] ^ prev[i];
        }
        Aes256EncryptBlock(key, input, out.data() + block);
        std::memcpy(prev, out.data() + block, 16);
    }
    return out;
}

bool Aes256CbcDecrypt(const uint8_t key[32], const uint8_t iv[16],
                      const std::vector<uint8_t>& ciphertext, std::vector<uint8_t>& plaintext_out) {
    if (ciphertext.empty() || ciphertext.size() % 16 != 0) {
        return false;
    }
    std::vector<uint8_t> out(ciphertext.size());
    uint8_t prev[16];
    std::memcpy(prev, iv, 16);
    for (size_t block = 0; block < ciphertext.size(); block += 16) {
        uint8_t decrypted[16];
        Aes256DecryptBlock(key, ciphertext.data() + block, decrypted);
        for (int i = 0; i < 16; ++i) {
            out[block + i] = decrypted[i] ^ prev[i];
        }
        std::memcpy(prev, ciphertext.data() + block, 16);
    }
    const uint8_t pad = out.back();
    if (pad == 0 || pad > 16 || pad > out.size()) {
        return false;
    }
    for (size_t i = out.size() - pad; i < out.size(); ++i) {
        if (out[i] != pad) {
            return false;
        }
    }
    out.resize(out.size() - pad);
    plaintext_out = std::move(out);
    return true;
}

bool SecureEqual(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= a[i] ^ b[i];
    }
    return diff == 0;
}

std::vector<uint8_t> RandomBytes(size_t count) {
    std::vector<uint8_t> out(count);
#if XER_PLATFORM_WINDOWS
    BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(count), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
#else
    std::ifstream urandom("/dev/urandom", std::ios::binary);
    urandom.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(count));
#endif
    return out;
}

}  // namespace XER::MVE
