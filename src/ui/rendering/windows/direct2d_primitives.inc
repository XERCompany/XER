// Shared Direct2D drawing-primitive implementations, included by both
// direct2d_engine.cc and direct2d_renderer.cc with D2D_CLASS defined to the
// class being implemented. The two renderers share an identical drawing
// feature set (same member names and types) and differ only in presentation
// architecture - keeping the primitives in one file eliminates the copies.

void D2D_CLASS::SetDpi(UINT dpi) {
    if (dpi == 0) {
        throw std::invalid_argument("DPI must be greater than zero");
    }
    if (dpi_ == dpi) {
        return;
    }
    if (frame_started_) {
        throw std::logic_error("Cannot change renderer DPI during an active frame");
    }

    dpi_ = dpi;
    if (dc_ != nullptr) {
        dc_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
    }
    ReleaseTargets();
}

void D2D_CLASS::PushClip(Layout::Rect rect) {
    RequireFrame();
    rect = NormalizeRect(rect);
    dc_->PushAxisAlignedClip(
        D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height),
        D2D1_ANTIALIAS_MODE_ALIASED
    );
}

void D2D_CLASS::FillRect(Layout::Rect rect, Theme::Color color, float radius) {
    RequireFrame();
    rect = NormalizeRect(rect);
    if (rect.width <= 0.0f || rect.height <= 0.0f) {
        return;
    }
    auto* brush = Brush();
    brush->SetColor(ToColor(color));

    const auto bounds = ToRect(rect);
    const float safe_radius = std::clamp(radius, 0.0f, std::min(rect.width, rect.height) / 2.0f);
    if (safe_radius == 0.0f) {
        dc_->FillRectangle(bounds, brush);
    } else {
        const auto rounded = D2D1::RoundedRect(bounds, safe_radius, safe_radius);
        dc_->FillRoundedRectangle(rounded, brush);
    }
    ++counters_.draw_calls;
}

void D2D_CLASS::FillRectLinearGradient(
    Layout::Rect rect, float radius,
    const std::vector<std::pair<float, Theme::Color>>& stops,
    float angle_deg) {
    RequireFrame();
    rect = NormalizeRect(rect);
    if (rect.width <= 0.0f || rect.height <= 0.0f || stops.empty()) {
        return;
    }
    if (stops.size() == 1) {
        FillRect(rect, stops.front().second, radius);
        return;
    }
    // Gradient line: the CSS spec geometry simplified — the axis runs
    // through the rect center along the angle, endpoints projected to
    // the rect edges. Good for the common vertical/horizontal/diagonal
    // cases; corner-aligned exactness is a documented approximation.
    const float rad = (angle_deg - 0.0f) * 3.14159265f / 180.0f;
    const float dx = std::sin(rad);
    const float dy = -std::cos(rad);
    const float cx = rect.x + rect.width * 0.5f;
    const float cy = rect.y + rect.height * 0.5f;
    // half-length of the gradient line: project rect half-extents onto
    // the axis.
    const float hl = std::fabs(rect.width * 0.5f * dx) +
                     std::fabs(rect.height * 0.5f * dy);
    const D2D1_POINT_2F p0{cx - dx * hl, cy - dy * hl};
    const D2D1_POINT_2F p1{cx + dx * hl, cy + dy * hl};

    std::vector<D2D1_GRADIENT_STOP> dstops;
    dstops.reserve(stops.size());
    for (const auto& s : stops) {
        D2D1_GRADIENT_STOP gs{};
        gs.position = std::clamp(s.first, 0.0f, 1.0f);
        gs.color = ToColor(s.second);
        dstops.push_back(gs);
    }
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(dc_->CreateGradientStopCollection(
            dstops.data(), static_cast<UINT32>(dstops.size()),
            D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP,
            collection.GetAddressOf()))) {
        FillRect(rect, stops.front().second, radius);
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> brush;
    if (FAILED(dc_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(p0, p1),
            collection.Get(), brush.GetAddressOf()))) {
        FillRect(rect, stops.front().second, radius);
        return;
    }
    const auto bounds = ToRect(rect);
    const float safe_radius = std::clamp(
        radius, 0.0f, std::min(rect.width, rect.height) / 2.0f);
    if (safe_radius == 0.0f) {
        dc_->FillRectangle(bounds, brush.Get());
    } else {
        const auto rounded =
            D2D1::RoundedRect(bounds, safe_radius, safe_radius);
        dc_->FillRoundedRectangle(rounded, brush.Get());
    }
    ++counters_.draw_calls;
}

void D2D_CLASS::FillRectRadialGradient(
    Layout::Rect rect, float radius,
    const std::vector<std::pair<float, Theme::Color>>& stops) {
    RequireFrame();
    rect = NormalizeRect(rect);
    if (rect.width <= 0.0f || rect.height <= 0.0f || stops.empty()) {
        return;
    }
    if (stops.size() == 1) {
        FillRect(rect, stops.front().second, radius);
        return;
    }
    std::vector<D2D1_GRADIENT_STOP> dstops;
    dstops.reserve(stops.size());
    for (const auto& s : stops) {
        D2D1_GRADIENT_STOP gs{};
        gs.position = std::clamp(s.first, 0.0f, 1.0f);
        gs.color = ToColor(s.second);
        dstops.push_back(gs);
    }
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(dc_->CreateGradientStopCollection(
            dstops.data(), static_cast<UINT32>(dstops.size()),
            D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP,
            collection.GetAddressOf()))) {
        FillRect(rect, stops.back().second, radius);
        return;
    }
    const D2D1_POINT_2F center{rect.x + rect.width * 0.5f,
                               rect.y + rect.height * 0.5f};
    Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> brush;
    if (FAILED(dc_->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(
                center, D2D1::Point2F(0.0f, 0.0f),
                rect.width * 0.5f, rect.height * 0.5f),
            collection.Get(), brush.GetAddressOf()))) {
        FillRect(rect, stops.back().second, radius);
        return;
    }
    const auto bounds = ToRect(rect);
    const float safe_radius = std::clamp(
        radius, 0.0f, std::min(rect.width, rect.height) / 2.0f);
    if (safe_radius == 0.0f) {
        dc_->FillRectangle(bounds, brush.Get());
    } else {
        const auto rounded =
            D2D1::RoundedRect(bounds, safe_radius, safe_radius);
        dc_->FillRoundedRectangle(rounded, brush.Get());
    }
    ++counters_.draw_calls;
}

void D2D_CLASS::StrokeRect(
    Layout::Rect rect,
    Theme::Color color,
    float width,
    float radius
) {
    RequireFrame();
    rect = NormalizeRect(rect);
    if (rect.width <= 0.0f || rect.height <= 0.0f || !(width > 0.0f)) {
        return;
    }
    auto* brush = Brush();
    brush->SetColor(ToColor(color));

    const auto bounds = ToRect(rect);
    const float safe_radius = std::clamp(radius, 0.0f, std::min(rect.width, rect.height) / 2.0f);
    if (safe_radius == 0.0f) {
        dc_->DrawRectangle(bounds, brush, width);
    } else {
        const auto rounded = D2D1::RoundedRect(bounds, safe_radius, safe_radius);
        dc_->DrawRoundedRectangle(rounded, brush, width);
    }
    ++counters_.draw_calls;
}

void D2D_CLASS::StrokeRectDashed(
    Layout::Rect rect,
    Theme::Color color,
    float width,
    float radius,
    int dash_style
) {
    if (dash_style == 0) {
        StrokeRect(rect, color, width, radius);
        return;
    }
    RequireFrame();
    rect = NormalizeRect(rect);
    if (rect.width <= 0.0f || rect.height <= 0.0f || !(width > 0.0f)) {
        return;
    }
    // Dash pattern units are multiples of the stroke width: the CSS
    // dashed/dotted rendering in browsers is UA-defined, so the common
    // 3/1 (dash) and 1/1 (dot, rounded caps) conventions apply.
    D2D1_STROKE_STYLE_PROPERTIES props{};
    props.dashStyle = D2D1_DASH_STYLE_CUSTOM;
    props.dashCap = D2D1_CAP_STYLE_ROUND;
    props.startCap = D2D1_CAP_STYLE_ROUND;
    props.endCap = D2D1_CAP_STYLE_ROUND;
    float dashes[2] = {3.0f, 1.0f};
    UINT32 count = 2;
    if (dash_style == 2) {
        dashes[0] = 0.1f;  // near-zero dash + round cap reads as a dot
        dashes[1] = 2.0f;
    }
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> stroke_style;
    if (FAILED(d2d_factory_->CreateStrokeStyle(
            props, dashes, count, stroke_style.GetAddressOf())) ||
        stroke_style == nullptr) {
        StrokeRect(rect, color, width, radius);
        return;
    }
    auto* brush = Brush();
    brush->SetColor(ToColor(color));
    const auto bounds = ToRect(rect);
    const float safe_radius = std::clamp(
        radius, 0.0f, std::min(rect.width, rect.height) / 2.0f);
    if (safe_radius == 0.0f) {
        dc_->DrawRectangle(bounds, brush, width, stroke_style.Get());
    } else {
        const auto rounded = D2D1::RoundedRect(bounds, safe_radius, safe_radius);
        dc_->DrawRoundedRectangle(rounded, brush, width, stroke_style.Get());
    }
    ++counters_.draw_calls;
}

void D2D_CLASS::DrawLine(
    Layout::Point start,
    Layout::Point end,
    Theme::Color color,
    float width
) {
    RequireFrame();
    if (!(width > 0.0f)) {
        return;
    }
    auto* brush = Brush();
    brush->SetColor(ToColor(color));
    dc_->DrawLine(
        D2D1::Point2F(start.x, start.y),
        D2D1::Point2F(end.x, end.y),
        brush,
        width
    );
    ++counters_.draw_calls;
}


namespace {

// CSS letter-spacing maps to per-glyph trailing advance in DirectWrite.
// SetCharacterSpacing is an IDWriteTextLayout1 addition, so older OS
// builds without it simply render unspaced text - a safe degradation.
// CSS line-height maps to uniform line spacing in DirectWrite - every
// line box takes the exact height instead of the font-derived one.
// SetLineSpacing(method, height, baseline) is base IDWriteTextLayout,
// so no layout1 query is needed; baseline at the documented 80% ratio.
inline void ApplyLineHeight(IDWriteTextLayout* layout,
                            const TextStyle& style) {
    if (!(style.line_height > 0.0f) || layout == nullptr) return;
    layout->SetLineSpacing(
        DWRITE_LINE_SPACING_METHOD_UNIFORM,
        style.line_height,
        style.line_height * 0.8f);
}

inline void ApplyLetterSpacing(IDWriteTextLayout* layout,
                               const TextStyle& style,
                               size_t wide_length) {
    if (style.letter_spacing == 0.0f || layout == nullptr) return;
    Microsoft::WRL::ComPtr<IDWriteTextLayout1> layout1;
    if (FAILED(layout->QueryInterface(IID_PPV_ARGS(&layout1))) || !layout1)
        return;
    const DWRITE_TEXT_RANGE full_range{
        0, static_cast<UINT32>(wide_length)};
    layout1->SetCharacterSpacing(0.0f, style.letter_spacing, 0.0f,
                                 full_range);
}

}  // namespace

void D2D_CLASS::DrawText(std::string_view text, Layout::Rect rect, TextStyle style) {
    RequireFrame();
    rect = NormalizeRect(rect);
    if (text.empty() || rect.width <= 0.0f || rect.height <= 0.0f) {
        return;
    }
    if (text.size() > std::numeric_limits<UINT32>::max()) {
        throw std::length_error("Text exceeds the supported DirectWrite length");
    }

    std::string& cache_key = key_scratch_;
    cache_key.clear();
    AppendStyleKey(cache_key, style);
    cache_key.push_back('\x1f');
    AppendNumber(cache_key, rect.width);
    cache_key.push_back('\x1f');
    AppendNumber(cache_key, rect.height);
    cache_key.push_back('\x1f');
    cache_key.append(text);
    cache_key.push_back('');
    cache_key.push_back(style.underline ? 'U' : '-');
    cache_key.push_back(style.strikethrough ? 'S' : '-');
    // Letter spacing participates in layout so it must be key material.
    cache_key.append(reinterpret_cast<const char*>(&style.letter_spacing),
                     sizeof(style.letter_spacing));
    cache_key.push_back(style.ellipsis ? 'E' : '-');
    cache_key.append(reinterpret_cast<const char*>(&style.line_height),
                     sizeof(style.line_height));
    cache_key.push_back(style.rtl ? 'R' : '-');
    cache_key.push_back(style.nowrap ? 'N' : '-');
    cache_key.append(reinterpret_cast<const char*>(&style.text_indent),
                     sizeof(style.text_indent));

    // Layout reuse across DrawTextLayout calls provokes an access
    // violation inside d2d1.dll on this driver/OS build (verified
    // 2026-11-21: cached path crashes at clip depth >=3, uncached
    // does not). Keep the LRU machinery but gate it behind an
    // explicit opt-in until the root cause is isolated — XER_DT_CACHE=1.
    const bool text_cache_on = [] {
        const char* v = std::getenv("XER_DT_CACHE");
        return v != nullptr && v[0] == '1';
    }();
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    auto* cached = text_cache_on
        ? LruGet(text_layouts_, text_layout_lru_, cache_key)
        : nullptr;
    if (cached != nullptr) {
        layout = *cached;
    } else {
        const auto wide_text = ToWideString(text);
        const auto format = CreateTextFormat(style);
        ThrowIfFailed(
            write_factory_->CreateTextLayout(
                wide_text.data(),
                static_cast<UINT32>(wide_text.size()),
                format.Get(),
                std::max(rect.width - style.text_indent, 0.0f),
                std::max(rect.height, 0.0f),
                layout.GetAddressOf()
            ),
            "IDWriteFactory::CreateTextLayout"
        );
        if (style.underline || style.strikethrough) {
            // Ranges count UTF-16 code units, so they must come from
            // the wide text - byte length of the UTF-8 input would
            // undershoot on multibyte text. Cached layouts carry their
            // decoration with them: the flags are cache-key material.
            const DWRITE_TEXT_RANGE full_range{
                0, static_cast<UINT32>(wide_text.size())};
            if (style.underline) layout->SetUnderline(TRUE, full_range);
            if (style.strikethrough)
                layout->SetStrikethrough(TRUE, full_range);
        }
        ApplyLetterSpacing(layout.Get(), style, wide_text.size());
        ApplyLineHeight(layout.Get(), style);
        if (style.rtl) {
            layout->SetReadingDirection(
                DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
        }
        if (style.nowrap) {
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        if (style.ellipsis) {
            // text-overflow: ellipsis - trimming needs no-wrap so long
            // lines truncate with "..." instead of flowing to a hidden
            // second line. Character granularity: words would clip whole.
            DWRITE_TRIMMING trimming{};
            trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            layout->SetTrimming(&trimming, nullptr);
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        if (text_cache_on) {
            LruPut(text_layouts_, text_layout_lru_, cache_key, layout, 256);
        }
    }

    auto* brush = Brush();
    // text-shadow: paint the offset copies beneath the glyphs, back
    // layer first. The layout is shared - shadows differ only in
    // origin and ink color, so no extra layout cost. Blur is
    // approximated the same way the glow/shimmer signatures diffuse
    // light: four alpha-graded satellite copies at half-radius
    // diagonals beneath the core copy — the eye reads the sum as a
    // gaussian falloff, no offscreen target required.
    for (auto it = style.shadows.rbegin(); it != style.shadows.rend(); ++it) {
        const float ox = rect.x + style.text_indent + it->x;
        const float oy = rect.y + it->y;
        if (it->blur > 0.0f) {
            const float r = it->blur * 0.5f;
            XER::UI::Theme::Color soft = it->color;
            soft.a *= 0.22f;
            brush->SetColor(ToColor(soft));
            const float dx[4] = {r, -r, r, -r};
            const float dy[4] = {r, r, -r, -r};
            for (int k = 0; k < 4; ++k) {
                dc_->DrawTextLayout(
                    D2D1::Point2F(ox + dx[k], oy + dy[k]),
                    layout.Get(), brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
            }
            XER::UI::Theme::Color core = it->color;
            core.a *= 0.55f;
            brush->SetColor(ToColor(core));
        } else {
            brush->SetColor(ToColor(it->color));
        }
        dc_->DrawTextLayout(
            D2D1::Point2F(ox, oy),
            layout.Get(),
            brush,
            D2D1_DRAW_TEXT_OPTIONS_NONE
        );
    }
    brush->SetColor(ToColor(style.color));
    // DRAW_TEXT_OPTIONS_CLIP is intentionally absent: with an active
    // axis-aligned clip stack it sends D2D down a glyph-clip path that
    // access-violates inside D2D1InvertMatrix on some driver builds.
    dc_->DrawTextLayout(
        D2D1::Point2F(rect.x + style.text_indent, rect.y),
        layout.Get(),
        brush,
        D2D1_DRAW_TEXT_OPTIONS_NONE
    );
    ++counters_.text_calls;
}

Layout::Size D2D_CLASS::MeasureText(std::string_view text, TextStyle style) const {
    if (text.empty()) {
        return {};
    }
    if (text.size() > std::numeric_limits<UINT32>::max()) {
        throw std::length_error("Text exceeds the supported DirectWrite length");
    }

    std::string& cache_key = key_scratch_;
    cache_key.clear();
    AppendStyleKey(cache_key, style);
    cache_key.append(reinterpret_cast<const char*>(&style.letter_spacing),
                     sizeof(style.letter_spacing));
    cache_key.append(reinterpret_cast<const char*>(&style.line_height),
                     sizeof(style.line_height));
    cache_key.push_back(style.rtl ? 'R' : '-');
    cache_key.push_back(style.nowrap ? 'N' : '-');
    cache_key.append(reinterpret_cast<const char*>(&style.text_indent),
                     sizeof(style.text_indent));
    cache_key.push_back('\x1f');
    cache_key.append(text);
    if (auto* cached = LruGet(measure_cache_, measure_lru_, cache_key);
        cached != nullptr) {
        return *cached;
    }

    const auto wide_text = ToWideString(text);
    const auto format = CreateTextFormat(style);
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    ThrowIfFailed(
        write_factory_->CreateTextLayout(
            wide_text.data(),
            static_cast<UINT32>(wide_text.size()),
            format.Get(),
            1'000'000.0f,
            1'000'000.0f,
            layout.GetAddressOf()
        ),
        "IDWriteFactory::CreateTextLayout"
    );

    ApplyLetterSpacing(layout.Get(), style, wide_text.size());
    ApplyLineHeight(layout.Get(), style);
    if (style.rtl) {
        layout->SetReadingDirection(
            DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
    }
    if (style.nowrap) {
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    DWRITE_TEXT_METRICS metrics{};
    ThrowIfFailed(layout->GetMetrics(&metrics), "IDWriteTextLayout::GetMetrics");
    const Layout::Size size(metrics.widthIncludingTrailingWhitespace, metrics.height);
    LruPut(measure_cache_, measure_lru_, cache_key, size, 1024);
    return size;
}

ID2D1SolidColorBrush* D2D_CLASS::Brush() {
    if (brush_ == nullptr) {
        ThrowIfFailed(
            dc_->CreateSolidColorBrush(
                D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f),
                brush_.GetAddressOf()
            ),
            "ID2D1DeviceContext::CreateSolidColorBrush"
        );
    }
    return brush_.Get();
}

Microsoft::WRL::ComPtr<IDWriteTextFormat> D2D_CLASS::CreateTextFormat(
    TextStyle style
) const {
    if (!(style.size > 0.0f)) {
        throw std::invalid_argument("Text size must be greater than zero");
    }

    const std::string cache_key = FormatKey(style);
    if (const auto cached = text_formats_.find(cache_key);
        cached != text_formats_.end()) {
        return cached->second;
    }

    // Consolas ships with every Windows since Vista — the guaranteed
    // monospace face (Cascadia is not installed by default). An explicit
    // CSS font-family wins over both defaults; DirectWrite falls back
    // through the system font link chain for unknown names, so a
    // misspelled family degrades instead of failing the frame.
    std::wstring family_wide;
    const wchar_t* family = style.monospace ? L"Consolas" : L"Segoe UI";
    if (!style.family.empty()) {
        const int need = MultiByteToWideChar(
            CP_UTF8, 0, style.family.data(),
            static_cast<int>(style.family.size()), nullptr, 0);
        if (need > 0) {
            family_wide.resize(static_cast<std::size_t>(need));
            MultiByteToWideChar(CP_UTF8, 0, style.family.data(),
                                static_cast<int>(style.family.size()),
                                family_wide.data(), need);
            family = family_wide.c_str();
        }
    }
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
    ThrowIfFailed(
        write_factory_->CreateTextFormat(
            family,
            nullptr,
            static_cast<DWRITE_FONT_WEIGHT>(std::clamp(style.weight, 1, 999)),
            style.italic ? DWRITE_FONT_STYLE_ITALIC
                         : DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            style.size,
            L"en-us",
            format.GetAddressOf()
        ),
        "IDWriteFactory::CreateTextFormat"
    );
    text_formats_.emplace(cache_key, format);
    return format;
}

void D2D_CLASS::DrawBackdropBlur(Layout::Rect rect, float radius) {
    RequireFrame();
    if (!(radius > 0.0f) || rect.width <= 0.0f || rect.height <= 0.0f) {
        return;
    }

    // Pure Direct2D elevation/scrim (no GDI GetDC(nullptr) screen capture,
    // which reads the desktop behind DWM-extended Direct2D surfaces).
    RECT client{};
    float client_dip_w = 0.0f;
    float client_dip_h = 0.0f;
    if (hwnd_ != nullptr && GetClientRect(hwnd_, &client)) {
        const float px_to_dip = 96.0f / static_cast<float>(dpi_);
        client_dip_w = static_cast<float>(client.right) * px_to_dip;
        client_dip_h = static_cast<float>(client.bottom) * px_to_dip;
    }

    auto* brush = Brush();
    if (client_dip_w > 0.0f && client_dip_h > 0.0f &&
        rect.width >= client_dip_w * 0.85f &&
        rect.height >= client_dip_h * 0.85f) {
        // Full-window modal backdrop (Dialog).
        brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.48f));
        dc_->FillRectangle(ToRect(rect), brush);
        ++counters_.draw_calls;
        return;
    }

    // Floating popover (ContextMenu / SelectOverlay): multi-step soft drop
    // shadow inside the caller's inflated halo rect.
    constexpr float kAlphas[4] = {0.035f, 0.055f, 0.08f, 0.11f};
    for (int i = 0; i < 4; ++i) {
        const float inset = static_cast<float>(i) * 2.0f;
        const float y_off = static_cast<float>(4 - i) * 1.0f;
        const float w = rect.width - 2.0f * inset;
        const float h = rect.height - 2.0f * inset;
        if (w <= 2.0f || h <= 2.0f) {
            break;
        }
        const D2D1_RECT_F r = D2D1::RectF(
            rect.x + inset,
            rect.y + inset + y_off,
            rect.x + inset + w,
            rect.y + inset + h + y_off);
        const float corner = std::min(12.0f - inset * 0.5f, std::min(w, h) * 0.5f);
        brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, kAlphas[i]));
        dc_->FillRoundedRectangle(
            D2D1::RoundedRect(r, corner, corner), brush);
    }
    ++counters_.draw_calls;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap> D2D_CLASS::LoadImageBitmap(
    const std::string& path) {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    // WIC needs COM; the app may already be initialized (S_FALSE is fine).
    const HRESULT co_hr =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    (void)co_hr;

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wic)))) {
        return bitmap;
    }
    const std::wstring wide_path = ToWideString(path);
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(
            wide_path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &decoder))) {
        return bitmap;
    }
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return bitmap;
    }
    Microsoft::WRL::ComPtr<IWICBitmapSource> source = frame;
    WICPixelFormatGUID pixel_format{};
    if (SUCCEEDED(frame->GetPixelFormat(&pixel_format)) &&
        pixel_format != GUID_WICPixelFormat32bppPBGRA) {
        Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
        if (SUCCEEDED(wic->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(
                frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0,
                WICBitmapPaletteTypeCustom))) {
            source = converter;
        }
    }
    dc_->CreateBitmapFromWicBitmap(
        source.Get(), nullptr, bitmap.GetAddressOf());
    return bitmap;
}

bool D2D_CLASS::DrawImage(std::string_view path, Layout::Rect rect,
                                 float opacity, float corner_radius,
                                 int fit) {
    RequireFrame();
    rect = NormalizeRect(rect);
    if (path.empty() || rect.width <= 0.0f || rect.height <= 0.0f ||
        !(opacity > 0.0f)) {
        return false;
    }

    const std::string key(path);
    auto it = image_cache_.find(key);
    if (it == image_cache_.end()) {
        auto bitmap = LoadImageBitmap(key);
        if (image_cache_.size() >= 64) {
            image_cache_.clear();
        }
        it = image_cache_.emplace(key, std::move(bitmap)).first;
    }
    const auto& bitmap = it->second;
    if (!bitmap) {
        return false;
    }

    auto bounds = ToRect(rect);
    D2D1_RECT_F src = D2D1::RectF(
        0.0f, 0.0f,
        static_cast<float>(bitmap->GetPixelSize().width),
        static_cast<float>(bitmap->GetPixelSize().height));
    // background-size fit modes: cover crops the source to the box's
    // aspect (centered); contain letterboxes the destination the same
    // way. Both keep the bitmap's aspect instead of stretching.
    if (fit != 0 && src.right > 0.0f && src.bottom > 0.0f) {
        const float img_aspect = src.right / src.bottom;
        const float box_aspect = rect.width / rect.height;
        if (fit == 1) {
            // cover: crop the longer source axis symmetrically.
            if (img_aspect > box_aspect) {
                const float want_w = src.bottom * box_aspect;
                const float crop = (src.right - want_w) * 0.5f;
                src.left += crop;
                src.right -= crop;
            } else {
                const float want_h = src.right / box_aspect;
                const float crop = (src.bottom - want_h) * 0.5f;
                src.top += crop;
                src.bottom -= crop;
            }
        } else {
            // contain: shrink the destination into a centered fit.
            if (img_aspect > box_aspect) {
                const float want_h = rect.width / img_aspect;
                const float pad = (rect.height - want_h) * 0.5f;
                bounds.top += pad;
                bounds.bottom -= pad;
            } else {
                const float want_w = rect.height * img_aspect;
                const float pad = (rect.width - want_w) * 0.5f;
                bounds.left += pad;
                bounds.right -= pad;
            }
        }
    }
    const float radius = std::clamp(
        corner_radius, 0.0f, std::min(rect.width, rect.height) / 2.0f);
    if (radius <= 0.0f) {
        dc_->DrawBitmap(
            bitmap.Get(), &bounds,
            std::clamp(opacity, 0.0f, 1.0f),
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
        ++counters_.image_calls;
        return true;
    }

    // Rounded clip via a geometric-mask layer (works for circles too:
    // radius == half the side yields an ellipse).
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> mask;
    const auto rounded = D2D1::RoundedRect(bounds, radius, radius);
    if (FAILED(d2d_factory_->CreateRoundedRectangleGeometry(
            rounded, mask.GetAddressOf()))) {
        return false;
    }
    const D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(
        D2D1::InfiniteRect(), mask.Get(),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::IdentityMatrix(), 1.0f, nullptr,
        D2D1_LAYER_OPTIONS_NONE);
    dc_->PushLayer(params, nullptr);
    dc_->DrawBitmap(
        bitmap.Get(), &bounds, std::clamp(opacity, 0.0f, 1.0f),
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
    dc_->PopLayer();
    ++counters_.image_calls;
    return true;
}

bool D2D_CLASS::DrawFrameBgra(const void* bgra, int width, int height,
                                     Layout::Rect dst_rect, float opacity) {
    RequireFrame();
    dst_rect = NormalizeRect(dst_rect);
    if (bgra == nullptr || width <= 0 || height <= 0 ||
        dst_rect.width <= 0.0f || dst_rect.height <= 0.0f ||
        !(opacity > 0.0f)) {
        return false;
    }

    // Staging bitmap on the D2D device — recreated only when the frame
    // dimensions change; pixel data is uploaded per frame.
    if (frame_bitmap_ == nullptr ||
        frame_bitmap_size_.width != static_cast<UINT32>(width) ||
        frame_bitmap_size_.height != static_cast<UINT32>(height)) {
        frame_bitmap_.Reset();
        const HRESULT hr = dc_->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(width),
                        static_cast<UINT32>(height)),
            nullptr, 0,
            D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                  D2D1_ALPHA_MODE_PREMULTIPLIED),
                static_cast<float>(dpi_), static_cast<float>(dpi_)),
            frame_bitmap_.GetAddressOf());
        if (FAILED(hr)) {
            return false;
        }
        frame_bitmap_size_ = D2D1::SizeU(static_cast<UINT32>(width),
                                         static_cast<UINT32>(height));
    }
    if (FAILED(frame_bitmap_->CopyFromMemory(
            nullptr, bgra, static_cast<UINT32>(width) * 4u))) {
        return false;
    }

    const D2D1_RECT_F dst = ToRect(dst_rect);
    const D2D1_RECT_F src = D2D1::RectF(0.0f, 0.0f,
                                       static_cast<float>(width),
                                       static_cast<float>(height));
    dc_->DrawBitmap(
        frame_bitmap_.Get(), &dst,
        std::clamp(opacity, 0.0f, 1.0f),
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
    ++counters_.image_calls;
    return true;
}

void D2D_CLASS::PushLayer(float opacity,
                                 std::uint32_t blend_mode, float blur) {
    RequireFrame();
    // Blend modes beyond source-over need composition effects; blur
    // inside a layer needs an ID2D1Effect chain — both are accepted
    // and currently fall back to a plain opacity layer.
    (void)blend_mode;
    (void)blur;
    const D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(
        D2D1::InfiniteRect(), nullptr,
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::IdentityMatrix(),
        std::clamp(opacity, 0.0f, 1.0f), nullptr,
        D2D1_LAYER_OPTIONS_NONE);
    dc_->PushLayer(params, nullptr);
    ++layer_depth_;
}

void D2D_CLASS::DrawBitmapRounded(ID2D1Bitmap* bitmap,
                                       Layout::Rect dst, float opacity,
                                       float corner_radius) {
    const auto bounds = ToRect(dst);
    const D2D1_RECT_F src = D2D1::RectF(
        0.0f, 0.0f,
        static_cast<float>(bitmap->GetPixelSize().width),
        static_cast<float>(bitmap->GetPixelSize().height));
    const float radius = std::clamp(
        corner_radius, 0.0f, std::min(dst.width, dst.height) / 2.0f);
    if (radius <= 0.0f) {
        dc_->DrawBitmap(
            bitmap, &bounds, std::clamp(opacity, 0.0f, 1.0f),
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> mask;
    const auto rounded = D2D1::RoundedRect(bounds, radius, radius);
    if (FAILED(d2d_factory_->CreateRoundedRectangleGeometry(
            rounded, mask.GetAddressOf()))) {
        return;
    }
    const D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(
        D2D1::InfiniteRect(), mask.Get(),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::IdentityMatrix(), 1.0f, nullptr,
        D2D1_LAYER_OPTIONS_NONE);
    dc_->PushLayer(params, nullptr);
    dc_->DrawBitmap(
        bitmap, &bounds, std::clamp(opacity, 0.0f, 1.0f),
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
    dc_->PopLayer();
}

bool D2D_CLASS::DrawResourcePixels(
    const void* bgra, std::uint32_t id, int width, int height,
    Layout::Rect dst, float opacity, float corner_radius) {
    RequireFrame();
    dst = NormalizeRect(dst);
    if (bgra == nullptr || width <= 0 || height <= 0 ||
        dst.width <= 0.0f || dst.height <= 0.0f ||
        !(opacity > 0.0f)) {
        return false;
    }
    auto& bitmap = resource_cache_[id];
    if (bitmap == nullptr) {
        if (resource_cache_.size() >= 256) {
            resource_cache_.clear();  // crude bound; host frees via ids
        }
        const HRESULT hr = dc_->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(width),
                        static_cast<UINT32>(height)),
            bgra, static_cast<UINT32>(width) * 4u,
            D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                  D2D1_ALPHA_MODE_PREMULTIPLIED),
                static_cast<float>(dpi_), static_cast<float>(dpi_)),
            bitmap.GetAddressOf());
        if (FAILED(hr) || bitmap == nullptr) {
            return false;
        }
    }
    DrawBitmapRounded(bitmap.Get(), dst, opacity, corner_radius);
    ++counters_.image_calls;
    return true;
}

bool D2D_CLASS::DrawVideoPixels(
    const void* bgra, std::uint32_t id, int width, int height,
    Layout::Rect dst, float opacity, float corner_radius) {
    RequireFrame();
    dst = NormalizeRect(dst);
    if (bgra == nullptr || width <= 0 || height <= 0 ||
        dst.width <= 0.0f || dst.height <= 0.0f ||
        !(opacity > 0.0f)) {
        return false;
    }
    auto& stage = video_stages_[id];
    if (stage.bitmap == nullptr ||
        stage.size.width != static_cast<UINT32>(width) ||
        stage.size.height != static_cast<UINT32>(height)) {
        stage.bitmap.Reset();
        const HRESULT hr = dc_->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(width),
                        static_cast<UINT32>(height)),
            nullptr, 0,
            D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                  D2D1_ALPHA_MODE_PREMULTIPLIED),
                static_cast<float>(dpi_), static_cast<float>(dpi_)),
            stage.bitmap.GetAddressOf());
        if (FAILED(hr) || stage.bitmap == nullptr) {
            return false;
        }
        stage.size = D2D1::SizeU(static_cast<UINT32>(width),
                                 static_cast<uint32_t>(height));
    }
    if (FAILED(stage.bitmap->CopyFromMemory(
            nullptr, bgra, static_cast<UINT32>(width) * 4u))) {
        return false;
    }
    DrawBitmapRounded(stage.bitmap.Get(), dst, opacity, corner_radius);
    ++counters_.image_calls;
    return true;
}

void D2D_CLASS::DrawShadow(
    Layout::Rect rect,
    float radius,
    float blur,
    Theme::Color color,
    float offset_x,
    float offset_y
) {
    RequireFrame();
    rect = NormalizeRect(rect);
    if (rect.width <= 0.0f || rect.height <= 0.0f || color.a <= 0.0f) {
        return;
    }
    // Shape-as-alpha trick: paint the element's rounded rect in opaque
    // black into an offscreen bitmap, then let the CLSID_D2D1Shadow
    // effect blur+tint that alpha. The intermediate is sized with a
    // blur margin on every side so the gaussian tail is not clipped.
    const float margin = blur * 1.5f + 4.0f;
    const float w = rect.width + 2.0f * margin;
    const float h = rect.height + 2.0f * margin;
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }

    Microsoft::WRL::ComPtr<ID2D1BitmapRenderTarget> off;
    if (FAILED(dc_->CreateCompatibleRenderTarget(
            D2D1::SizeF(w, h), off.GetAddressOf())) || off == nullptr) {
        return;
    }
    off->BeginDraw();
    off->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> black;
    if (FAILED(off->CreateSolidColorBrush(
            D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), black.GetAddressOf()))) {
        off->EndDraw();
        return;
    }
    const float safe_radius = std::clamp(
        radius, 0.0f, std::min(rect.width, rect.height) / 2.0f);
    const auto shape = D2D1::RoundedRect(
        D2D1::RectF(margin, margin, margin + rect.width, margin + rect.height),
        safe_radius, safe_radius);
    off->FillRoundedRectangle(shape, black.Get());
    if (FAILED(off->EndDraw())) {
        return;
    }

    Microsoft::WRL::ComPtr<ID2D1Bitmap> input;
    if (FAILED(off->GetBitmap(input.GetAddressOf())) || input == nullptr) {
        return;
    }
    // CLSID_D2D1Shadow as a local constant: the SDK only defines the
    // symbol in dxguid.lib, which the link lines do not carry - the
    // GUID value itself is a frozen public constant, so spelling it
    // out avoids a new import library for one identifier.
    constexpr GUID kClsidShadow = {
        0xc67ea361, 0x1863, 0x4e69,
        {0x89, 0xdb, 0x69, 0x5d, 0x3e, 0x9a, 0x5b, 0x6b}};
    Microsoft::WRL::ComPtr<ID2D1Effect> shadow;
    if (FAILED(dc_->CreateEffect(kClsidShadow, shadow.GetAddressOf()))) {
        return;
    }
    shadow->SetInput(0, input.Get());
    // CSS blur radius is roughly twice the gaussian standard deviation.
    shadow->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION,
                     std::max(blur, 0.0f) * 0.5f);
    shadow->SetValue(D2D1_SHADOW_PROP_COLOR,
                     D2D1::Vector4F(color.r, color.g, color.b, color.a));
    // Bitmap pixel (margin, margin) is the element's top-left; the
    // offset shift applies on top, matching the CSS x/y order.
    dc_->DrawImage(shadow.Get(),
                   D2D1::Point2F(rect.x - margin + offset_x,
                                 rect.y - margin + offset_y),
                   D2D1::RectF(0.0f, 0.0f, w, h),
                   D2D1_INTERPOLATION_MODE_LINEAR);
    ++counters_.draw_calls;
}
#include <cmath>

