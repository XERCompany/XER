#pragma once

// Windows OS integration for XER UI apps — the three shell touchpoints
// every desktop app is expected to have and a custom-rendered toolkit
// must implement by hand:
//
//   tray icon: notification-area presence with a context menu, the
//     standard minimize-to-tray lifecycle for audio/server-style apps
//   global hotkeys: system-wide key chords that reach the app even
//     unfocused — media-key-style transport control is the canonical use
//   taskbar progress: the taskbar button overlay progress bar, the
//     shell's standard channel for long-operation feedback
//
// All three are opt-in per window and inert until the matching setup
// call; nothing here creates shell objects the app did not ask for.

#include <functional>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace XER::UI::Platform {

#ifdef _WIN32

class OsIntegration {
public:
	// Bind to a top-level window. Safe to call once per window; repeated
	// calls re-bind (the window owns destruction).
	explicit OsIntegration(HWND hwnd);
	~OsIntegration();

	OsIntegration(const OsIntegration&) = delete;
	OsIntegration& operator=(const OsIntegration&) = delete;

	// ---- tray ----
	// Add a notification-area icon. icon may be null for the app default.
	bool TrayAdd(HICON icon, const std::wstring& tooltip);
	// Menu items are simple id/label pairs — keep the model flat: tray
	// menus are not the place for hierarchy.
	void TraySetMenu(std::vector<std::pair<int, std::wstring>> items);
	void TrayRemove();
	// Called when a tray menu item is chosen. Install once.
	void SetOnTrayCommand(std::function<void(int id)> callback);

	// ---- global hotkeys ----
	// modifiers: MOD_CONTROL/MOD_ALT/MOD_SHIFT/MOD_WIN or-combined,
	// vk: virtual-key code. Returns the hotkey id (>0) or 0 on failure
	// (typically: chord already claimed by another app — shell-wide
	// hotkeys are a global namespace).
	int RegisterHotkey(UINT modifiers, UINT vk);
	void UnregisterHotkey(int id);
	void SetOnHotkey(std::function<void(int id)> callback);

	// ---- taskbar progress ----
	enum class ProgressState { Off, Indeterminate, Normal, Paused, Error };
	bool SetTaskbarProgress(ProgressState state, unsigned long long completed,
	                        unsigned long long total);

	// Feed window messages — the host window proc must forward
	// WM_COMMAND, WM_HOTKEY and the tray callback message here.
	// Returns true when the message was consumed.
	bool HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

private:
	HWND hwnd_ = nullptr;
	bool tray_added_ = false;
	UINT tray_callback_ = 0;
	bool com_initialized_ = false;
	void* taskbar_list_ = nullptr;  // ITaskbarList3*, kept opaque here
	std::vector<std::pair<int, std::wstring>> tray_items_;
	std::function<void(int)> on_tray_command_;
	std::function<void(int)> on_hotkey_;
};

#endif // _WIN32

} // namespace XER::UI::Platform
