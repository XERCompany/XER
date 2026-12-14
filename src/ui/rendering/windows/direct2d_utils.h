#pragma once

// Shared Direct2D helpers extracted from copy-pasted anonymous-namespace
// utilities in direct2d_engine.cc and direct2d_renderer.cc:
// HRESULT error throwing, degenerate-rect normalization, UTF-8 conversion
// and the LRU cache-insert routine used by the text-format caches.

#include <algorithm>
#include <limits>
#include <list>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

#include <windows.h>

#include "ui/layout/geometry.h"
#include "helper/string_utils.h"

namespace XER::UI::Rendering::Windows::Detail {

inline void ThrowIfFailed(HRESULT result, const char* operation) {
    if (SUCCEEDED(result)) {
        return;
    }
    std::ostringstream message;
    message << operation << " failed with HRESULT 0x" << std::hex
            << static_cast<unsigned long>(result);
    throw std::runtime_error(message.str());
}

inline Layout::Rect NormalizeRect(Layout::Rect rect) {
    // Widgets occasionally compute negative extents (overflowed columns,
    // empty tracks, undersized panels). Degenerate geometry must not
    // abort the whole paint pass — clamp to zero so the call becomes a
    // no-op instead of throwing mid-frame.
    rect.width = std::max(0.0f, rect.width);
    rect.height = std::max(0.0f, rect.height);
    return rect;
}

inline std::wstring ToWideString(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("Text exceeds the supported UTF-8 length");
    }

    std::wstring wide = XER::Helper::String::Utf8ToWide(text);
    if (wide.empty() && !text.empty()) {
        throw std::runtime_error("Text is not valid UTF-8");
    }
    return wide;
}

// LRU insert; evicts the least-recently-used entry once `cap` is exceeded.
template <typename Map>
void LruPut(Map& map, std::list<std::string>& order, const std::string& key,
            typename Map::mapped_type::value_type value, std::size_t cap) {
    order.push_front(key);
    map.emplace(
        key,
        typename Map::mapped_type{std::move(value), order.begin()});
    while (map.size() > cap) {
        map.erase(order.back());
        order.pop_back();
    }
}

}  // namespace XER::UI::Rendering::Windows::Detail
