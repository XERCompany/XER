// JavaScript-facing compression codec — unified with the shared helper
// implementation in helper/compression_codec.h (previously a byte-identical
// copy of the zlib deflate/inflate logic). Kept as an alias so existing
// XER::JavaScript::Common::CompressionCodec references keep compiling.

#pragma once

#include "helper/compression_codec.h"

namespace XER::JavaScript::Common {

using CompressionCodec = XER::Common::CompressionCodec;

}  // namespace XER::JavaScript::Common
