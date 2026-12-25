// Data Matrix ECC200 round-trip tests: encode through the library encoder,
// decode through the grid path. Coverage spans corner-condition geometry
// (mapping sizes mod 8), multi-region tiling, multi-block interleaving,
// digit-pair compression, padding and Reed-Solomon error correction.
#include "../../src/content/mve/mve_datamatrix.h"
#include "../../src/content/mve/mve_datamatrix_encode.h"
#include "../../src/content/mve/mve_reed_solomon.h"
#include "../../src/content/mve/mve_image.h"

#include <cstdio>
#include <string>
#include <vector>
#include <cstring>
#include <algorithm>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { \
    std::printf("FAIL %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {

bool RoundTrip(const std::string& text, int expected_dim = 0) {
    std::vector<uint8_t> modules;
    int dim = 0;
    if (!XER::MVE::EncodeDataMatrix(text, &modules, &dim)) {
        std::printf("  encode failed for \"%s\"\n", text.c_str());
        return false;
    }
    if (expected_dim != 0 && dim != expected_dim) {
        std::printf("  dim mismatch for \"%s\": got %d want %d\n",
                    text.c_str(), dim, expected_dim);
        return false;
    }
    const auto result = XER::MVE::DecodeDataMatrixGrid(modules, dim, dim);
    if (!result.valid || result.text != text) {
        std::printf("  round-trip mismatch for \"%s\": valid=%d text=\"%s\" err=\"%s\"\n",
                    text.c_str(), result.valid ? 1 : 0, result.text.c_str(),
                    result.error.c_str());
        return false;
    }
    return true;
}

// Render a module grid into a scaled grayscale image with quiet zone,
// mirroring RenderQrImage — dark modules on white.
XER::MVE::GrayImage RenderDm(const std::vector<uint8_t>& modules, int dim,
                             int scale = 5, int quiet = 2) {
    const int total = dim + quiet * 2;
    XER::MVE::GrayImage img(total * scale, total * scale);
    std::fill(img.pixels.begin(), img.pixels.end(), 255);
    for (int y = 0; y < dim; ++y) {
        for (int x = 0; x < dim; ++x) {
            if (!modules[static_cast<size_t>(y) * dim + x]) continue;
            for (int dy = 0; dy < scale; ++dy) {
                for (int dx = 0; dx < scale; ++dx) {
                    img.pixels[static_cast<size_t>((y + quiet) * scale + dy) * img.width +
                               (x + quiet) * scale + dx] = 0;
                }
            }
        }
    }
    return img;
}

}  // namespace

int main() {
    // Reed-Solomon base-1 known-answer vectors (independently computed —
    // see the python fixture math): correct one and two byte errors.
    {
        XER::MVE::GaloisField256 gf(0x12D);
        uint8_t clean[] = {66, 131, 129, 200, 55, 229, 180, 148, 78, 130};
        uint8_t one[10] = {66, 131, 212, 200, 55, 229, 180, 148, 78, 130};
        CHECK(XER::MVE::ReedSolomonCorrect(gf, one, 10, 5, 1));
        CHECK(std::memcmp(one, clean, 10) == 0);
        uint8_t two[10] = {67, 131, 129, 200, 55, 229, 180, 20, 78, 130};
        CHECK(XER::MVE::ReedSolomonCorrect(gf, two, 10, 5, 1));
        CHECK(std::memcmp(two, clean, 10) == 0);
    }

    // Basic round-trips across the small single-region sizes. Each mapping
    // size exercises different corner geometry (mod 8 / mod 4 families).
    CHECK(RoundTrip("A", 10));
    CHECK(RoundTrip("AB", 10));
    CHECK(RoundTrip("HELLO", 12));
    CHECK(RoundTrip("XER-OK", 14));
    CHECK(RoundTrip("MegaVisionEye", 18));

    // Digit pairs compress two digits per codeword.
    CHECK(RoundTrip("12", 10));
    CHECK(RoundTrip("0123456789", 12));
    CHECK(RoundTrip("A1", 10));   // odd digit tail mixes pair+single

    // Padding: payload shorter than capacity fills with the pseudo-random
    // pad sequence; decode must stop at the first pad codeword.
    CHECK(RoundTrip("Z", 10));

    // Larger payloads span bigger single-region symbols.
    CHECK(RoundTrip("https://xer.example/datamatrix", 22));
    {
        std::string big(40, 'W');
        CHECK(RoundTrip(big, 26));
    }

    // Multi-region tiling: 32x32 and up tile 2x2+ data regions with their
    // own finder/timing borders.
    {
        std::string payload(60, 'R');
        CHECK(RoundTrip(payload, 32));
    }
    {
        std::string payload(80, 'M');
        CHECK(RoundTrip(payload, 36));
    }

    // Multi-block interleaving: 52x52 splits 204 data codewords across two
    // RS blocks. Payload sized to force the 52x52 symbol.
    {
        std::string payload(200, 'I');
        CHECK(RoundTrip(payload, 52));
    }

    // Reed-Solomon correction: flipping data modules within the correction
    // capacity still decodes. 16x16 carries 12 ecc bytes per block — up to
    // 6 codewords correctable; flip one module conservatively.
    {
        std::vector<uint8_t> modules;
        int dim = 0;
        CHECK(XER::MVE::EncodeDataMatrix("CORRECT-ME", &modules, &dim));
        // Flip interior data modules (avoid finder/timing borders: rows and
        // cols 0 and dim-1, plus interior module (2,2) is data).
        modules[static_cast<size_t>(2) * dim + 2] ^= 1;
        const auto result = XER::MVE::DecodeDataMatrixGrid(modules, dim, dim);
        CHECK(result.valid);
        CHECK(result.text == "CORRECT-ME");
    }

    // Beyond correction capacity the decode must fail cleanly, not crash
    // or emit garbage marked valid.
    {
        std::vector<uint8_t> modules;
        int dim = 0;
        CHECK(XER::MVE::EncodeDataMatrix("DESTROY", &modules, &dim));
        for (int y = 1; y < dim - 1; ++y) {
            for (int x = 1; x < dim - 1; ++x) {
                if ((x + y) % 2 == 0) modules[static_cast<size_t>(y) * dim + x] ^= 1;
            }
        }
        const auto result = XER::MVE::DecodeDataMatrixGrid(modules, dim, dim);
        CHECK(!result.valid);
    }

    // Invalid inputs degrade gracefully.
    {
        const auto bad = XER::MVE::DecodeDataMatrixGrid({}, 0, 0);
        CHECK(!bad.valid);
        std::vector<uint8_t> odd(11 * 11, 0);
        const auto unsized = XER::MVE::DecodeDataMatrixGrid(odd, 11, 11);
        CHECK(!unsized.valid);
    }

    // Image-space end-to-end: render at scale with quiet zone, run the full
    // finder detection + grid sampling pipeline.
    {
        std::vector<uint8_t> modules;
        int dim = 0;
        CHECK(XER::MVE::EncodeDataMatrix("SCREEN-CAPTURE", &modules, &dim));
        const auto img = RenderDm(modules, dim, 5);
        const auto r = XER::MVE::DecodeDataMatrix(img);
        CHECK(r.valid);
        CHECK(r.text == "SCREEN-CAPTURE");
    }
    {
        std::vector<uint8_t> modules;
        int dim = 0;
        CHECK(XER::MVE::EncodeDataMatrix("dm-in-video", &modules, &dim));
        const auto img = RenderDm(modules, dim, 5);
        const auto r = XER::MVE::DecodeDataMatrix(img);
        CHECK(r.valid);
        CHECK(r.text == "dm-in-video");
    }
    {
        // Smaller pitch (3px modules) and digit-pair compression.
        std::vector<uint8_t> modules;
        int dim = 0;
        CHECK(XER::MVE::EncodeDataMatrix("SN-2024-0042-XR", &modules, &dim));
        const auto img = RenderDm(modules, dim, 3);
        const auto r = XER::MVE::DecodeDataMatrix(img);
        CHECK(r.valid);
        CHECK(r.text == "SN-2024-0042-XR");
    }
    {
        // Blank frames must not produce hits.
        XER::MVE::GrayImage blank(120, 120);
        std::fill(blank.pixels.begin(), blank.pixels.end(), 255);
        CHECK(!XER::MVE::DecodeDataMatrix(blank).valid);
    }

    // Mixed content: letters, digits, punctuation typical of URLs and
    // serial numbers seen in video frames.
    CHECK(RoundTrip("SN-2024-0042-XR", 16));
    CHECK(RoundTrip("user@example.com", 18));

    if (failures == 0) {
        std::printf("datamatrix: all tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
