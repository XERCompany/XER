#pragma once

// Cryptography for MVE face-template protection.
//
// AES-256 in CBC mode with PKCS7 padding, hand-written (no external crypto
// libraries per project constraints). Keys are derived from passphrases with
// PBKDF2-HMAC-SHA256; SHA-256 is implemented here as well since it is needed
// for both derivation and template integrity tags.

#include <cstdint>
#include <string>
#include <vector>

namespace XER::MVE {

// SHA-256 digest of a byte string.
std::vector<uint8_t> Sha256(const uint8_t* data, size_t len);
std::vector<uint8_t> Sha256(const std::vector<uint8_t>& data);

// PBKDF2-HMAC-SHA256 key derivation.
std::vector<uint8_t> Pbkdf2Sha256(const std::string& password, const std::vector<uint8_t>& salt,
                                  int iterations, size_t key_len);

// AES-256 block primitive: encrypt/decrypt one 16-byte block.
void Aes256EncryptBlock(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]);
void Aes256DecryptBlock(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]);

// CBC mode with PKCS7 padding.
std::vector<uint8_t> Aes256CbcEncrypt(const uint8_t key[32], const uint8_t iv[16],
                                      const std::vector<uint8_t>& plaintext);
bool Aes256CbcDecrypt(const uint8_t key[32], const uint8_t iv[16],
                      const std::vector<uint8_t>& ciphertext, std::vector<uint8_t>& plaintext_out);

// Constant-time comparison for integrity tags.
bool SecureEqual(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b);

// Random bytes from the OS CSPRNG.
std::vector<uint8_t> RandomBytes(size_t count);

}  // namespace XER::MVE
