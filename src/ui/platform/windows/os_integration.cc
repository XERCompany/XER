#include "os_integration.h"

#ifdef _WIN32

#include <objbase.h>
#include <shobjidl.h>

namespace XER::UI::Platform {

namespace {

// Private window-message id for tray callbacks, in the WM_APP range
// where apps own the namespace.
constexpr UINT kTrayCallbackBase = WM_APP + 0x51;

} // namespace

OsIntegration::OsIntegration(HWND hwnd) : hwnd_(hwnd) {
	tray_callback_ = kTrayCallbackBase;
	// ITaskbarList3 needs COM; CoInitialize is cheap when already done
	// and the shell object is far too useful to fail hard on.
	if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
		com_initialized_ = true;
	}
}

OsIntegration::~OsIntegration() {
	TrayRemove();
	if (taskbar_list_ != nullptr) {
		static_cast<ITaskbarList3*>(taskbar_list_)->Release();
	}
	if (com_initialized_) {
		CoUninitialize();
	}
}

bool OsIntegration::TrayAdd(HICON icon, const std::wstring& tooltip) {
	NOTIFYICONDATAW data{};
	data.cbSize = sizeof(data);
	data.hWnd = hwnd_;
	data.uID = 1;
	data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
	data.uCallbackMessage = tray_callback_;
	data.hIcon = icon != nullptr ? icon
	                             : static_cast<HICON>(LoadImageW(
	                                   GetModuleHandleW(nullptr),
	                                   MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0,
	                                   LR_DEFAULTSIZE | LR_SHARED));
	wcsncpy_s(data.szTip, tooltip.c_str(), _TRUNCATE);
	if (!Shell_NotifyIconW(NIM_ADD, &data)) {
		return false;
	}
	tray_added_ = true;
	return true;
}

void OsIntegration::TraySetMenu(
    std::vector<std::pair<int, std::wstring>> items) {
	tray_items_ = std::move(items);
}

void OsIntegration::TrayRemove() {
	if (!tray_added_) {
		return;
	}
	NOTIFYICONDATAW data{};
	data.cbSize = sizeof(data);
	data.hWnd = hwnd_;
	data.uID = 1;
	Shell_NotifyIconW(NIM_DELETE, &data);
	tray_added_ = false;
}

void OsIntegration::SetOnTrayCommand(std::function<void(int id)> callback) {
	on_tray_command_ = std::move(callback);
}

int OsIntegration::RegisterHotkey(UINT modifiers, UINT vk) {
	// The id namespace is per-process; use a rolling counter base in the
	// private range so ids stay stable for unregistering.
	static int next_id = 0xC000;
	const int id = next_id++;
	if (!RegisterHotKey(hwnd_, id, modifiers | MOD_NOREPEAT, vk)) {
		return 0;
	}
	return id;
}

void OsIntegration::UnregisterHotkey(int id) {
	if (hwnd_ != nullptr && id != 0) {
		UnregisterHotKey(hwnd_, id);
	}
}

void OsIntegration::SetOnHotkey(std::function<void(int id)> callback) {
	on_hotkey_ = std::move(callback);
}

bool OsIntegration::SetTaskbarProgress(ProgressState state,
                                       unsigned long long completed,
                                       unsigned long long total) {
	if (!com_initialized_) {
		return false;
	}
	if (taskbar_list_ == nullptr) {
		ITaskbarList3* list = nullptr;
		const HRESULT hr = CoCreateInstance(
		    CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
		    IID_PPV_ARGS(&list));
		if (FAILED(hr) || list == nullptr) {
			return false;
		}
		list->HrInit();
		taskbar_list_ = list;
	}
	auto* list = static_cast<ITaskbarList3*>(taskbar_list_);
	TBPFLAG flags = TBPF_NOPROGRESS;
	switch (state) {
		case ProgressState::Indeterminate: flags = TBPF_INDETERMINATE; break;
		case ProgressState::Normal: flags = TBPF_NORMAL; break;
		case ProgressState::Paused: flags = TBPF_PAUSED; break;
		case ProgressState::Error: flags = TBPF_ERROR; break;
		case ProgressState::Off: default: break;
	}
	list->SetProgressState(hwnd_, flags);
	if (flags == TBPF_NORMAL || flags == TBPF_PAUSED || flags == TBPF_ERROR) {
		list->SetProgressValue(hwnd_, completed, total == 0 ? 1 : total);
	}
	return true;
}

bool OsIntegration::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
	if (msg == WM_HOTKEY) {
		if (on_hotkey_) {
			on_hotkey_(static_cast<int>(wparam));
		}
		return true;
	}
	if (msg == tray_callback_) {
		// Right-button up on the icon is the tray-menu moment; with the
		// flat model there is no persistent menu — commands map through
		// the callback, and apps that need visual menus own them.
		if (lparam == WM_LBUTTONUP) {
			// Left click: surface activation (id 0) so apps can restore
			// the window — the most common tray behavior.
			if (on_tray_command_) {
				on_tray_command_(0);
			}
		} else if (lparam == WM_RBUTTONUP && !tray_items_.empty()) {
			// Flat popup built on demand — tray menus are ephemeral.
			// SetForegroundWindow first: without it the menu does not
			// dismiss when the user clicks away (documented shell quirk).
			HMENU menu = CreatePopupMenu();
			for (const auto& [id, label] : tray_items_) {
				AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(id),
				            label.c_str());
			}
			POINT pt{};
			GetCursorPos(&pt);
			SetForegroundWindow(hwnd_);
			const UINT chosen = static_cast<UINT>(TrackPopupMenu(
			    menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd_,
			    nullptr));
			DestroyMenu(menu);
			if (chosen != 0 && on_tray_command_) {
				on_tray_command_(static_cast<int>(chosen));
			}
		}
		return true;
	}
	if (msg == WM_COMMAND && on_tray_command_) {
		on_tray_command_(static_cast<int>(LOWORD(wparam)));
		return true;
	}
	return false;
}

} // namespace XER::UI::Platform

#endif // _WIN32
