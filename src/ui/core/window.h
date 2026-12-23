#ifndef XER_UI_CORE_WINDOW_H
#define XER_UI_CORE_WINDOW_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <windows.h>

#include "../layout/geometry.h"
#include "../theme/theme.h"

namespace XER::UI::Widgets {
class Widget;
}

namespace XER::UI::Rendering {
class Renderer;
}

namespace XER::UI::Core {

class UiEventBus;

// Per-painted-frame render diagnostics. Updated on every successful WM_PAINT;
// use it to quantify "broken frames" (frame time, repaint coverage) instead of
// guessing from screenshots.
struct RenderStats {
    std::uint64_t frames = 0;        // completed paints since window creation
    double last_frame_ms = 0.0;      // last paint incl. Present/vsync wait
    double avg_frame_ms = 0.0;       // exponential moving average (alpha 0.1)
    float last_damage_pct = 100.0f;  // % of client area repainted last frame
    bool last_frame_full = true;     // last paint covered (nearly) the client
};

/**
 * Window - Main window class with small interface
 *
 * Deep module hiding WinAPI complexity:
 * - Create(): Window creation and registration
 * - Show()/Hide(): Visibility control
 * - Close(): Window destruction
 * - SetContent(): Widget tree attachment
 *
 * All WinAPI details (WNDCLASS, CreateWindowEx, message handling) hidden.
 */
class Window : public std::enable_shared_from_this<Window> {
public:
    using Callback = std::function<void()>;

    Window();
    ~Window();

    // Small interface - core operations only
    bool Create(const std::string& title, int width, int height);
    void Show();
    void Hide();
    void Close();
    void Minimize();
    void ToggleMaximize();
    bool IsWindowMaximized() const;

    // Frameless IDE-style window chrome: removes the native caption bar while
    // preserving DWM shadow, Aero Snap, resize borders, and rounded corners.
    // `is_interactive` returns true for DIP client points inside the titlebar
    // that belong to interactive widgets (menus, search bar, window buttons)
    // so empty titlebar areas act as native HTCAPTION drag/snap regions.
    void SetCustomTitleBar(bool enabled, float height_dip = 38.0f);
    bool HasCustomTitleBar() const;
    void SetTitleBarHitTest(std::function<bool(Layout::Point)> is_interactive);

    // Content management
    void SetContent(std::shared_ptr<Widgets::Widget> root);
    std::shared_ptr<Widgets::Widget> GetContent() const;
    void SetTheme(Theme::Variant variant);
    Theme::Variant GetTheme() const;
    // Loads custom design tokens from a JSON theme file
    // (theme/theme_loader.h: colors + metrics over a Light/Dark base)
    // and repaints. Returns false and fills `error` on parse failure;
    // the previous theme is kept.
    bool SetThemeFile(const std::string& path, std::string* error = nullptr);
    // Applies a fully custom token set built in code (e.g. an
    // app-specific palette derived from a builtin variant). The tokens
    // persist until ClearTheme() or the next SetTheme()/SetThemeFile()
    // call — SetTheme(variant) restores the builtin variant outright.
    void SetTokens(Theme::Tokens tokens);
    // Drops any custom token set (SetTokens/SetThemeFile) so the window
    // renders with the builtin Light/Dark variant again.
    void ClearTheme();

    // ── CSS styling (XER::Content::CSS engine) ─────────────────────
    // Replaces the window's active stylesheet. Selectors match widget
    // style identity: tag (widget type, lowercased — e.g. `button`),
    // `#id` (SetStyleId), `.class` (AddStyleClass), `[attr]` /
    // `[attr=v]` (SetStyleAttribute; `disabled` is synthesized),
    // pseudo-states `:hover` `:active` `:focus`, combinators ` ` `>`
    // `+` `~`, and inline declarations via SetInlineStyle.
    //
    // Universally applied without per-widget code: margin (+longhands),
    // width/height fixed extents, display:none, visibility:hidden,
    // opacity/filter/transform in the compositor. Design-token
    // properties (background-color, accent-color, radius, font-size...
    // — see style/style_values.h) set on the ROOT selector cascade
    // into the window Theme::Tokens automatically. Widget-specific
    // visuals read GetComputedStyle()/StyleValue().
    //
    // Example:
    //   window.SetStyleSheet(R"(
    //       :root { accent-color: #7c3aed; radius: 10px; }
    //       button { margin: 4px; }
    //       button:hover { opacity: 0.85; }
    //       .hidden { display: none; }
    //   )");
    void SetStyleSheet(std::string_view css_text);
    // Appends an additional sheet (later sheets win at equal
    // specificity) — e.g. an application theme over the base widgets
    // sheet.
    void AddStyleSheet(std::string_view css_text);
    // Loads a stylesheet from a .css file (UTF-8). Returns false and
    // fills `error` when the file cannot be read; the current sheets
    // stay untouched in that case.
    bool SetStyleSheetFile(const std::string& path,
                           std::string* error = nullptr);
    // Drops all stylesheets; widgets return to unstyled geometry.
    void ClearStyleSheets();
    // Empty after a successful paint; otherwise returns the most recent native paint error.
    std::string GetLastRenderError() const;
    // Frame-time and damage-coverage counters for the last painted frames.
    RenderStats GetRenderStats() const;

    // Injects a custom Renderer implementation (e.g. a stream renderer
    // that forwards frames to xer_engine_ui_render.exe). Call before or
    // after Create(); an existing default renderer is replaced. The
    // window takes ownership. Passing nullptr restores the default
    // Direct2D renderer on the next frame.
    void SetRenderer(std::unique_ptr<Rendering::Renderer> renderer);

    // UI event system shared with the WidgetTree: event filters +
    // listeners observe/mutate input events before dispatch, render
    // hooks run around each painted frame. The window keeps the bus
    // alive; the WidgetTree sees it via SetEventBus.
    void SetEventBus(std::shared_ptr<UiEventBus> bus);
    std::shared_ptr<UiEventBus> GetEventBus() const;

    // Schedules a full client-area repaint on the next WM_PAINT.
    void Invalidate();
    // Invokes `callback` on the UI thread every `interval_ms` while the window
    // exists. Pass an empty callback to stop. Repaints only occur when widgets
    // report changes, so an idle callback is nearly free.
    void SetFrameCallback(std::function<void()> callback, std::uint32_t interval_ms = 33);

    // Browser-style requestAnimationFrame for this window's widget tree:
    // the callback runs on the UI thread once per frame tick, before the
    // tree advances its own animation state — invalidations raised inside
    // are painted in the same frame. The argument is the frame delta in
    // seconds. Unlike SetFrameCallback (single slot, replaced on every
    // call) any number of subscriptions coexist; each returns an id for
    // CancelRequestAnimation. The frame timer already runs while the
    // window exists, so subscribing is free of timer management.
    std::uint64_t StartRequestAnimation(
        std::function<void(double dt_seconds)> callback);
    void CancelRequestAnimation(std::uint64_t id);

    // Callbacks
    void SetOnClose(Callback callback);
    void SetOnResize(std::function<void(int, int)> callback);

    // WM_CLOSE veto seam: when set, the guard runs on the UI thread at the
    // top of the WM_CLOSE handler — BEFORE the window is destroyed (and
    // before the close-hooks/on_close notifications). Returning false
    // cancels the close entirely so unsaved-changes prompts can keep the
    // window alive; returning true lets teardown proceed normally.
    // Covers every close path that reaches WM_CLOSE: the title-bar close
    // button, Alt+F4 and the system menu.
    void SetCloseGuard(std::function<bool()> guard);

    // Additional close observers, invoked while the window is still
    // alive during WM_CLOSE teardown (and once more if the Window object
    // is destroyed without a prior WM_CLOSE). Used by DevTools to shut
    // down inspector windows synchronously with their target.
    // Returns a handle for RemoveCloseHook.
    std::uint64_t AddCloseHook(Callback callback);
    void RemoveCloseHook(std::uint64_t id);

    // Properties
    void SetTitle(const std::string& title);
    std::string GetTitle() const;

    // When true, WM_CLOSE hides the window instead of destroying it, so it
    // can be shown again with Show(). Used for secondary/tool windows.
    void SetCloseHides(bool hides);

    void SetSize(int width, int height);
    void GetSize(int* width, int* height) const;

    // Window size limits in pixels (outer window size). 0 = unconstrained.
    // Enforced via WM_GETMINMAXINFO while the window is being resized.
    void SetSizeLimits(int min_width, int min_height, int max_width, int max_height);

    void SetPosition(int x, int y);
    void GetPosition(int* x, int* y) const;

    // Platform access (when direct WinAPI access needed)
    HWND GetHWND() const;

    bool IsVisible() const;
    bool IsClosed() const;

    // Internal message handler (called by static WindowProc)
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleNativeMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    // Prevent copying
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace XER::UI::Core

#endif // XER_UI_CORE_WINDOW_H
