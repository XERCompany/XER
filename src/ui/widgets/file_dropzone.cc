#include "file_dropzone.h"
#include "style/style_values.h"

#include <sstream>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

FileDropzone::FileDropzone() = default;

void FileDropzone::SetHint(std::string hint) {
    hint_ = std::move(hint);
}

void FileDropzone::SetOnDrop(
    std::function<void(const std::vector<std::string>&)> callback) {
    on_drop_ = std::move(callback);
}

void FileDropzone::SetOnBrowse(std::function<void()> callback) {
    on_browse_ = std::move(callback);
}

void FileDropzone::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    const auto b = GetBounds();

    Theme::Color fill = tokens.surface;
    if (hovered_) {
        fill = tokens.hover;
    }
    renderer.FillRect(b, fill, tokens.radius_large);

    // Dashed border: short segments along each edge — the dashed outline
    // is the near-universal dropzone signifier.
    Theme::Color edge = tokens.border;
    if (flash_clock_ >= 0.0 && flash_clock_ < 0.6) {
        edge = tokens.accent;
    }
    const float dash = 6.0f;
    const float gap = 4.0f;
    for (float x = b.x; x < b.Right() - dash; x += dash + gap) {
        renderer.DrawLine({x, b.y}, {x + dash, b.y}, edge, 1.2f);
        renderer.DrawLine({x, b.Bottom()}, {x + dash, b.Bottom()}, edge, 1.2f);
    }
    for (float y = b.y; y < b.Bottom() - dash; y += dash + gap) {
        renderer.DrawLine({b.x, y}, {b.x, y + dash}, edge, 1.2f);
        renderer.DrawLine({b.Right(), y}, {b.Right(), y + dash}, edge, 1.2f);
    }

    Rendering::TextStyle style;
    style.color = tokens.muted;
    style.size = 13.0f;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
    const auto measured = renderer.MeasureText(hint_, style);
    renderer.DrawText(hint_,
                      {b.x + (b.width - measured.width) * 0.5f,
                       b.y + (b.height - measured.height) * 0.5f,
                       measured.width + 2.0f, measured.height + 2.0f},
                      style);

    if (flash_clock_ >= 0.0 && flash_clock_ < 0.6) {
        Theme::Color flash = tokens.accent;
        flash.a = 0.10f * static_cast<float>(1.0 - flash_clock_ / 0.6);
        renderer.FillRect(b, flash, tokens.radius_large);
    }
}

bool FileDropzone::HandleEvent(const Event& event) {
    switch (event.type) {
        case Event::Type::MouseMove:
            hovered_ = GetBounds().Contains(event.position);
            break;
        case Event::Type::Click:
            if (GetBounds().Contains(event.position) && on_browse_) {
                on_browse_();
                return true;
            }
            break;
        case Event::Type::FileDrop: {
            if (!GetBounds().Contains(event.position)) {
                return false;
            }
            std::vector<std::string> paths;
            std::istringstream stream(event.text);
            std::string line;
            while (std::getline(stream, line)) {
                if (!line.empty()) {
                    paths.push_back(line);
                }
            }
            flash_clock_ = 0.0;
            if (on_drop_ && !paths.empty()) {
                on_drop_(paths);
            }
            return true;
        }
        default:
            break;
    }
    return false;
}

void FileDropzone::Tick(double dt_seconds) {
    if (flash_clock_ >= 0.0) {
        flash_clock_ += dt_seconds;
        if (flash_clock_ > 0.6) {
            flash_clock_ = -1.0;
        }
    }
    Widget::Tick(dt_seconds);
}

} // namespace XER::UI::Widgets
