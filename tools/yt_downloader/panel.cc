#include "panel.h"

#include <algorithm>
#include <fstream>
#include "ui/layout/flex.h"
#include "ui/rendering/windows/software_renderer.h"
#include "ui/theme/theme.h"
#include "ui/widgets/widget_tree.h"

namespace XER::YouTube {

std::string_view Panel::Styles() {
    return R"CSS(
        #title { font-size: 22px; font-weight: 650; }
        #viewer { font-size: 16px; font-weight: 600; }
        #hint { text-align: center; color: #bcc8de; }
        #status { text-overflow: ellipsis; white-space: nowrap; }
        .field { font-size: 13px; font-weight: 550; }
    )CSS";
}

Panel::Panel() {
    using Style = W::ButtonStyle;
    title = Add<W::Label>("YTDownloader");
    title->SetStyleId("title");
    engine = Add<W::Badge>("XER", W::BadgeVariant::Accent);
    theme = Add<W::Button>("Светлая тема", Style::Outline);
    line = Add<W::Separator>();
    urlLabel = Add<W::Label>("Ссылка на видео");
    link = Add<W::TextInput>();
    link->SetPlaceholder("https://www.youtube.com/watch?v=…");
    show = Add<W::Button>("Просмотр", Style::Secondary);
    formatLabel = Add<W::Label>("Формат, разрешение, частота кадров и звук");
    format = Add<W::Select>();
    inspect = Add<W::Button>("Форматы", Style::Outline);
    folderLabel = Add<W::Label>("Папка назначения");
    folder = Add<W::Label>();
    browse = Add<W::Button>("Выбрать", Style::Outline);
    rights = Add<W::Checkbox>();
    permission = Add<W::Label>("Я владелец видео или получил разрешение на скачивание");
    download = Add<W::Button>("Скачать", Style::Primary);
    cancel = Add<W::Button>("Отмена", Style::Outline);
    open = Add<W::Button>("Открыть папку", Style::Ghost);
    progress = Add<W::Progress>();
    status = Add<W::Label>();
    status->SetStyleId("status");
    viewer = Add<W::Label>("Предпросмотр");
    viewer->SetStyleId("viewer");
    hide = Add<W::Button>("Закрыть", Style::Ghost);
    hint = Add<W::Label>("Вставьте ссылку и нажмите «Просмотр»");
    hint->SetStyleId("hint");
    studio = Add<W::Button>("YouTube Studio", Style::Ghost);
    takeout = Add<W::Button>("Google Takeout", Style::Ghost);
    for (const auto& field : {urlLabel, formatLabel, folderLabel})
        field->AddStyleClass("field");
}

void Panel::Layout(const Rect& b) {
    SetBounds(b);
    const float pad = b.height < 510 ? 12.f : 20.f;
    const float left = std::clamp(b.width * .46f, 418.f, 556.f);
    const float x = b.x + pad, y = b.y + pad;
    const float right = x + left + pad;
    const float width = b.x + b.width - pad - right;
    title->Layout({x, y, 170, 34});
    engine->Layout({x + 180, y + 5, 50, 24});
    theme->Layout({right + width - 138, y, 138, 32});
    line->Layout({x, y + 42, b.width - 2 * pad, 1});

    const float top = y + 54;
    const float step = std::clamp((b.height - 2 * pad - 218) / 3.f, 62.f, 84.f);
    auto row = [&](int number, auto& label, auto& control, auto& action) {
        const auto pos = top + step * number;
        label->Layout({x, pos, left, 20});
        const auto cells =
            UI::Layout::DistributeRow({x, pos + 22, left, 34}, {128, 108}, {1, 0}, 8);
        control->Layout(cells[0]);
        action->Layout(cells[1]);
    };
    row(0, urlLabel, link, show);
    row(1, formatLabel, format, inspect);
    row(2, folderLabel, folder, browse);
    const float actions = top + step * 3;
    rights->Layout({x, actions, 22, 22});
    permission->Layout({x + 30, actions - 1, left - 30, 24});
    auto cells =
        UI::Layout::DistributeRow({x, actions + 36, left, 36}, {108, 92, 140}, {1, 0, 0}, 8);
    download->Layout(cells[0]);
    cancel->Layout(cells[1]);
    open->Layout(cells[2]);
    progress->Layout({x, actions + 88, left, 8});
    status->Layout({x, actions + 104, left, 28});

    viewer->Layout({right, top, width - 102, 30});
    hide->Layout({right + width - 100, top, 100, 30});
    const float bottom = b.y + b.height - pad - 34;
    preview = {right, top + 40, width, bottom - top - 50};
    hint->Layout({right + 6, preview.y + preview.height / 2 - 14, width - 12, 28});
    studio->Layout({right, bottom, width / 2, 34});
    takeout->Layout({right + width / 2, bottom, width / 2, 34});
}

void Panel::Render(UI::Rendering::Renderer& r, const UI::Theme::Tokens& tokens) {
    r.FillRect(preview, {0.036f, 0.047f, 0.072f}, tokens.radius_large);
}

int CheckPanel(bool snapshot) {
    auto panel = std::make_shared<Panel>();
    W::WidgetTree tree;
    tree.SetRoot(panel);
    tree.SetStyleSheet(Panel::Styles());
    UI::Theme::Provider theme;
    UI::Rendering::Windows::SoftwareRenderer renderer(nullptr);
    if (snapshot) {
        panel->format->SetOptions({"Авто • Лучшее видео со звуком"});
        panel->format->SetSelectedIndex(0);
        panel->status->SetText("Вставьте ссылку и нажмите «Форматы» или выберите «Авто».");
        panel->folder->SetText("Downloads");
        panel->cancel->SetEnabled(false);
        panel->download->SetEnabled(false);
        panel->hide->SetEnabled(false);
        theme.SetVariant(UI::Theme::Variant::Dark);
        renderer.SetDpi(96);
        renderer.SetClearColor(theme.GetTokens().background);
        tree.Layout({0, 0, 1160, 604}, theme.GetTokens());
        tree.Render(renderer, theme.GetTokens());
        if (!renderer.Pixels()) return 21;
        std::ofstream file("YTDownloader.bgra", std::ios::binary);
        file.write(reinterpret_cast<const char*>(renderer.Pixels()), 1160 * 604 * 4);
        file.close();
        return file ? 0 : 22;
    }
    panel->format->SetOptions({"Auto", "MP4 1080p"});
    panel->format->SetSelectedIndex(1);
    for (auto variant : {UI::Theme::Variant::Light, UI::Theme::Variant::Dark}) {
        theme.SetVariant(variant);
        renderer.SetClearColor(theme.GetTokens().background);
        for (unsigned dpi : {96u, 144u, 192u}) {
            renderer.SetDpi(dpi);
            for (auto size : {panel->GetMinSize(), panel->GetPreferredSize()}) {
                tree.Layout({0, 0, size.width, size.height}, theme.GetTokens());
                tree.Render(renderer, theme.GetTokens());
                const auto status = panel->status->GetBounds();
                if (!renderer.Pixels() || renderer.PixelWidth() != int(size.width * dpi / 96) ||
                    panel->preview.width < 260 || status.y + status.height > size.height ||
                    panel->format->GetSelectedIndex() != 1)
                    return 20;
            }
        }
    }
    return 0;
}
}  // namespace XER::YouTube
