// anime_overlay.h — anime companion overlay for host windows.
//
// ShowAnimeCompanion(HWND) spawns a transparent click-through layered
// window docked to the host's bottom-right corner with a live AnimeGirl
// inside — breathing, blinking, following the cursor across the screen
// (polled globally, so her gaze works even though the overlay itself
// never takes input). The overlay tracks the host's position, hides
// itself when the host minimizes, and dies with it.
//
// Rendering is the headless WidgetTree + SoftwareRenderer pair the tests
// use, presented per-pixel-alpha through UpdateLayeredWindow on a
// dedicated UI thread — the caller's message loop is never touched.
#pragma once

#ifdef _WIN32

namespace XER::UI::Overlays {

// HWND is void* here to keep windows.h out of the header.
void ShowAnimeCompanion(void* host_window);
void HideAnimeCompanion();
bool AnimeCompanionVisible();

}  // namespace XER::UI::Overlays
#endif  // _WIN32
