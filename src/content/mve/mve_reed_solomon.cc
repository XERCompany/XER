#include "mve_reed_solomon.h"

#include <algorithm>
#include <cstring>

namespace XER::MVE {

GaloisField256::GaloisField256(uint32_t primitive) {
    // Tables for the given primitive polynomial, generator alpha = 2.
    uint16_t x = 1;
    for (int i = 0; i < 255; ++i) {
        exp_table[i] = static_cast<uint8_t>(x);
        log_table[x] = static_cast<uint8_t>(i);
        x <<= 1;
        if (x & 0x100) {
            x ^= static_cast<uint16_t>(primitive);
        }
    }
    for (int i = 255; i < 512; ++i) {
        exp_table[i] = exp_table[i - 255];
    }
    log_table[0] = 0;  // undefined mathematically; keeps lookups safe
}

uint8_t GaloisField256::Multiply(uint8_t a, uint8_t b) const {
    if (a == 0 || b == 0) {
        return 0;
    }
    return exp_table[log_table[a] + log_table[b]];
}

uint8_t GaloisField256::Divide(uint8_t a, uint8_t b) const {
    if (a == 0 || b == 0) {
        return 0;
    }
    return exp_table[(log_table[a] + 255 - log_table[b]) % 255];
}

namespace {

// Polynomial over GF(256) with coefficients stored highest-degree-first,
// mirroring the layout of RS codewords (first byte = highest degree). This
// follows the algorithm structure of the Apache-2.0 zxing ReedSolomonDecoder
// (Euclidean variant), re-implemented in C++.
struct Poly {
    // coeffs[0] is the coefficient of x^(len-1).
    std::vector<uint8_t> coeffs;

    static Poly Zero() { return Poly{{0}}; }
    static Poly One() { return Poly{{1}}; }

    int Degree() const { return static_cast<int>(coeffs.size()) - 1; }
    bool IsZero() const { return coeffs.size() == 1 && coeffs[0] == 0; }

    // Coefficient of x^degree.
    uint8_t CoeffAt(int degree) const {
        return coeffs[coeffs.size() - 1 - static_cast<size_t>(degree)];
    }

    static Poly Monomial(const GaloisField256& gf, int degree, uint8_t coeff) {
        (void)gf;
        Poly p;
        p.coeffs.assign(static_cast<size_t>(degree) + 1, 0);
        p.coeffs[0] = coeff;
        return p;
    }

    static Poly TrimLeadingZeros(Poly p) {
        size_t first_nonzero = 0;
        while (first_nonzero < p.coeffs.size() - 1 && p.coeffs[first_nonzero] == 0) {
            ++first_nonzero;
        }
        p.coeffs.erase(p.coeffs.begin(), p.coeffs.begin() + static_cast<long>(first_nonzero));
        return p;
    }

    Poly AddOrSubtract(const GaloisField256& gf, const Poly& other) const {
        (void)gf;  // xor needs no tables
        const Poly* smaller = this;
        const Poly* larger = &other;
        if (coeffs.size() > other.coeffs.size()) {
            std::swap(smaller, larger);
        }
        std::vector<uint8_t> sum = larger->coeffs;
        const size_t diff = larger->coeffs.size() - smaller->coeffs.size();
        for (size_t i = 0; i < smaller->coeffs.size(); ++i) {
            sum[diff + i] ^= smaller->coeffs[i];
        }
        return TrimLeadingZeros(Poly{std::move(sum)});
    }

    Poly Multiply(const GaloisField256& gf, const Poly& other) const {
        if (IsZero() || other.IsZero()) {
            return Zero();
        }
        std::vector<uint8_t> product(coeffs.size() + other.coeffs.size() - 1, 0);
        for (size_t i = 0; i < coeffs.size(); ++i) {
            for (size_t j = 0; j < other.coeffs.size(); ++j) {
                product[i + j] ^= gf.Multiply(coeffs[i], other.coeffs[j]);
            }
        }
        return TrimLeadingZeros(Poly{std::move(product)});
    }

    Poly MultiplyScalar(const GaloisField256& gf, uint8_t scalar) const {
        if (scalar == 0) {
            return Zero();
        }
        if (scalar == 1) {
            return *this;
        }
        Poly out;
        out.coeffs.resize(coeffs.size());
        for (size_t i = 0; i < coeffs.size(); ++i) {
            out.coeffs[i] = gf.Multiply(coeffs[i], scalar);
        }
        return out;
    }

    Poly MultiplyByMonomial(const GaloisField256& gf, int degree, uint8_t coeff) const {
        if (coeff == 0) {
            return Zero();
        }
        Poly out;
        out.coeffs.assign(coeffs.size() + static_cast<size_t>(degree), 0);
        for (size_t i = 0; i < coeffs.size(); ++i) {
            out.coeffs[i] = gf.Multiply(coeffs[i], coeff);
        }
        return TrimLeadingZeros(std::move(out));
    }

    // Horner evaluation at alpha^exp.
    uint8_t EvaluateAtExp(const GaloisField256& gf, int exp) const {
        if (exp == 0) {
            // x = 1: sum of coefficients (xor in GF(2^n)).
            uint8_t acc = 0;
            for (uint8_t c : coeffs) {
                acc ^= c;
            }
            return acc;
        }
        const uint8_t x = gf.Exp(exp);
        uint8_t y = coeffs[0];
        for (size_t i = 1; i < coeffs.size(); ++i) {
            const uint8_t yx = (y == 0 || x == 0) ? 0 : gf.exp_table[gf.log_table[y] + gf.log_table[x]];
            y = yx ^ coeffs[i];
        }
        return y;
    }
};

}  // namespace

bool ReedSolomonCorrect(const GaloisField256& gf, uint8_t* data, int block_size, int ecc_bytes,
                        int gen_base) {
    // 1. Syndromes: evaluate the received polynomial at alpha^i for
    //    i in [0, ecc_bytes) (QR generator base 0). The syndrome polynomial
    //    stores S_0 in the highest degree position.
    std::vector<uint8_t> syndrome_coeffs(static_cast<size_t>(ecc_bytes), 0);
    bool all_zero = true;
    for (int i = 0; i < ecc_bytes; ++i) {
        // Evaluate the received block as a high-degree-first polynomial.
        uint8_t y = data[0];
        const uint8_t x = gf.Exp(i + gen_base);
        for (int k = 1; k < block_size; ++k) {
            y = (y == 0 ? 0 : gf.exp_table[gf.log_table[y] + gf.log_table[x]]) ^ data[k];
        }
        syndrome_coeffs[static_cast<size_t>(ecc_bytes) - 1 - i] = y;
        if (y != 0) {
            all_zero = false;
        }
    }
    if (all_zero) {
        return true;
    }
    Poly syndrome = Poly::TrimLeadingZeros(Poly{syndrome_coeffs});

    // 2. Euclidean algorithm: a = x^R, b = syndrome; iterate until
    //    deg(r) < R/2. Produces sigma (error locator) and omega (evaluator).
    const int R = ecc_bytes;
    Poly r_last = Poly::Monomial(gf, R, 1);
    Poly r = syndrome;
    Poly t_last = Poly::Zero();
    Poly t = Poly::One();

    while (!r.IsZero() && 2 * r.Degree() >= R) {
        Poly r_last_last = r_last;
        Poly t_last_last = t_last;
        r_last = r;
        t_last = t;
        if (r_last.IsZero()) {
            return false;
        }
        r = r_last_last;
        Poly q = Poly::Zero();
        const uint8_t denom_leading = r_last.CoeffAt(r_last.Degree());
        const uint8_t dlt_inverse = gf.Divide(1, denom_leading);
        while (r.Degree() >= r_last.Degree() && !r.IsZero()) {
            const int degree_diff = r.Degree() - r_last.Degree();
            const uint8_t scale = gf.Multiply(r.CoeffAt(r.Degree()), dlt_inverse);
            q = q.AddOrSubtract(gf, Poly::Monomial(gf, degree_diff, scale));
            r = r.AddOrSubtract(gf, r_last.MultiplyByMonomial(gf, degree_diff, scale));
        }
        t = q.Multiply(gf, t_last).AddOrSubtract(gf, t_last_last);
        if (!r.IsZero() && r.Degree() >= r_last.Degree()) {
            return false;  // division failed to reduce degree
        }
    }

    const uint8_t sigma_tilde_at_zero = t.CoeffAt(0);
    if (sigma_tilde_at_zero == 0) {
        return false;
    }
    const uint8_t inverse = gf.Divide(1, sigma_tilde_at_zero);
    Poly sigma = t.MultiplyScalar(gf, inverse);
    Poly omega = r.MultiplyScalar(gf, inverse);

    // 3. Chien search: find roots of sigma. Locations are the inverses of
    //    the roots. numErrors is the degree of sigma.
    const int num_errors = sigma.Degree();
    if (num_errors == 0 || num_errors * 2 > ecc_bytes) {
        return false;
    }
    std::vector<uint8_t> error_locations;
    if (num_errors == 1) {
        error_locations.push_back(sigma.CoeffAt(1));
    } else {
        for (int i = 1; i < 256 && static_cast<int>(error_locations.size()) < num_errors; ++i) {
            if (sigma.EvaluateAtExp(gf, i) == 0) {
                error_locations.push_back(gf.Divide(1, gf.Exp(i)));
            }
        }
        if (static_cast<int>(error_locations.size()) != num_errors) {
            return false;
        }
    }

    // 4. Error positions within the block.
    std::vector<int> positions;
    for (uint8_t loc : error_locations) {
        const int pos = block_size - 1 - gf.Log(loc);
        if (pos < 0) {
            return false;
        }
        positions.push_back(pos);
    }

    // 5. Forney magnitudes: omega(Xi^-1) / prod_{j != i} (1 + Xj * Xi^-1).
    for (size_t i = 0; i < error_locations.size(); ++i) {
        const uint8_t xi_inverse = gf.Divide(1, error_locations[i]);
        uint8_t denominator = 1;
        for (size_t j = 0; j < error_locations.size(); ++j) {
            if (i != j) {
                denominator = gf.Multiply(denominator, 1 ^ gf.Multiply(error_locations[j], xi_inverse));
            }
        }
        if (denominator == 0) {
            return false;
        }
        uint8_t magnitude =
            gf.Multiply(omega.EvaluateAtExp(gf, gf.Log(xi_inverse)), gf.Divide(1, denominator));
        // Generator-base correction (zxing findErrorMagnitudes): for base b
        // the magnitude scales by Xi^(-b). Trivial for QR's base 0; Data
        // Matrix base 1 multiplies by xi_inverse.
        if (gen_base != 0) {
            const int factor_exp =
                static_cast<int>((static_cast<long>(gf.Log(xi_inverse)) * gen_base) % 255);
            magnitude = gf.Multiply(magnitude, gf.Exp(factor_exp));
        }
        data[positions[i]] ^= magnitude;
    }

    // Verify: syndromes must now vanish.
    for (int i = 0; i < ecc_bytes; ++i) {
        uint8_t y = data[0];
        const uint8_t x = gf.Exp(i + gen_base);
        for (int k = 1; k < block_size; ++k) {
            y = (y == 0 ? 0 : gf.exp_table[gf.log_table[y] + gf.log_table[x]]) ^ data[k];
        }
        if (y != 0) {
            return false;
        }
    }
    return true;
}

}  // namespace XER::MVE
