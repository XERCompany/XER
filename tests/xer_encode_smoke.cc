#include "xer/xer_encode.h"
#include <iostream>

int main() {
    const Xer::XerEncode codec;
    const auto input = Xer::XerBuffer::FromString("let answer = 42;");
    const auto encoded = codec.Encode(input, "smoke");
    std::string error;
    const auto decoded = codec.Decode(encoded.bin_payload, {}, &error);
    if (decoded.bytes() != input.bytes()) {
        std::cerr << "XER round trip failed: " << error << '\n';
        return 1;
    }
}
