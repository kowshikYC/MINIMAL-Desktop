#pragma once
#include <windows.h>
#include <wrl/client.h>
#include <string>
#include <stdexcept>
#include <filesystem>
#include <cstdio>
#include <utility>
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
inline void Check(HRESULT hr, const char* where) {
    if (FAILED(hr)) {
        char s[256]; sprintf_s(s, "%s (HRESULT 0x%08lX)", where, static_cast<unsigned long>(hr));
        throw std::runtime_error(s);
    }
}
inline std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (!n) throw std::runtime_error("Invalid UTF-8");
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}
inline fs::path ExecutablePath() {
    std::wstring s(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, s.data(), static_cast<DWORD>(s.size()));
    if (!n || n >= s.size()) throw std::runtime_error("Cannot find executable path");
    s.resize(n); return fs::path(s);
}
constexpr UINT WM_VIDEO_FRAME = WM_APP + 1;
constexpr UINT WM_VIDEO_ERROR = WM_APP + 2;
constexpr UINT WM_TRAY = WM_APP + 3;
