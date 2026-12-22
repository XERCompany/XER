#include "helper/string_utils.h"

#ifdef _WIN32
#include <climits>
#include <windows.h>

namespace XER::Helper::String {

std::wstring Utf8ToWide(std::string_view utf8) {
	if (utf8.empty() || utf8.size() > INT_MAX) {
		return {};
	}
	const int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
	                                    utf8.data(), static_cast<int>(utf8.size()),
	                                    nullptr, 0);
	if (len <= 0) {
		return {};
	}
	std::wstring out(static_cast<std::size_t>(len), L'\0');
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
	                        static_cast<int>(utf8.size()), out.data(), len) !=
	    len) {
		return {};
	}
	return out;
}

std::string WideToUtf8(std::wstring_view wide) {
	if (wide.empty() || wide.size() > INT_MAX) {
		return {};
	}
	const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
	                                    static_cast<int>(wide.size()), nullptr,
	                                    0, nullptr, nullptr);
	if (len <= 0) {
		return {};
	}
	std::string out(static_cast<std::size_t>(len), '\0');
	if (WideCharToMultiByte(CP_UTF8, 0, wide.data(),
	                        static_cast<int>(wide.size()), out.data(), len,
	                        nullptr, nullptr) != len) {
		return {};
	}
	return out;
}

}  // namespace XER::Helper::String
#endif
