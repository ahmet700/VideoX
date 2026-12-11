#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace videox {

constexpr UINT IDI_APP_ICON = 101;

// Custom window messages shared across modules
constexpr UINT WM_VX_PROGRESS     = WM_APP + 100; // wParam = percent (0..1000 for 0.1% steps), lParam = ProgressPayload* (owned by receiver)
constexpr UINT WM_VX_FINISHED     = WM_APP + 101; // wParam = bool success, lParam = FinishPayload* (owned by receiver)
constexpr UINT WM_VX_LOG          = WM_APP + 102; // lParam = std::wstring* (owned by receiver)
constexpr UINT WM_VX_PROBE_DONE   = WM_APP + 103; // lParam = ProbePayload* (owned by receiver)
constexpr UINT WM_VX_ENV_READY    = WM_APP + 104; // Sent to MainWindow when FFmpeg & GPU probe finishes
constexpr UINT WM_VX_CHILD_CLOSED = WM_APP + 105; // wParam = ModuleId

enum class ModuleId : WPARAM {
    Split = 1,
    Merge = 2,
    Convert = 3,
    Enhance = 4
};

struct ProgressPayload {
    double percent = 0.0;       // 0.0 .. 100.0
    double outTimeSec = 0.0;    // Current output timestamp
    double totalSec = 0.0;      // Expected total duration
    double elapsedSec = 0.0;    // Wall-clock elapsed seconds
    std::wstring speed;         // e.g. L"14.2x"
    std::wstring statusText;    // Optional override text
};

struct FinishPayload {
    bool success = false;
    bool cancelled = false;
    int exitCode = -1;
    double elapsedSec = 0.0;
    std::wstring message;
    std::wstring errorDetail;
    std::wstring outputPath;    // File or folder to open
};

// UTF-8 <-> UTF-16 conversion helpers
inline std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        // Fallback to active codepage if not valid UTF-8
        needed = MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (needed <= 0) return {};
        std::wstring out(static_cast<size_t>(needed), L'\0');
        MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
        return out;
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

inline std::wstring TrimWide(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

inline std::string TrimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) ++start;
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) --end;
    return s.substr(start, end - start);
}

inline std::wstring ToLowerWide(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

// Format seconds to HH:MM:SS or HH:MM:SS.mmm
inline std::wstring FormatDuration(double sec, bool withMillis = false) {
    if (sec < 0.0 || !std::isfinite(sec)) sec = 0.0;
    int64_t totalMs = static_cast<int64_t>(std::llround(sec * 1000.0));
    int64_t hours = totalMs / 3600000;
    int64_t mins  = (totalMs % 3600000) / 60000;
    int64_t secs  = (totalMs % 60000) / 1000;
    int64_t ms    = totalMs % 1000;

    wchar_t buf[64];
    if (withMillis) {
        std::swprintf(buf, 64, L"%02lld:%02lld:%02lld.%03lld",
                      static_cast<long long>(hours), static_cast<long long>(mins),
                      static_cast<long long>(secs), static_cast<long long>(ms));
    } else {
        std::swprintf(buf, 64, L"%02lld:%02lld:%02lld",
                      static_cast<long long>(hours), static_cast<long long>(mins),
                      static_cast<long long>(secs));
    }
    return buf;
}

// Format seconds strictly for FFmpeg CLI (e.g. "125.500") using '.' decimal separator
inline std::wstring FormatSecondsForFFmpeg(double sec) {
    if (sec < 0.0 || !std::isfinite(sec)) sec = 0.0;
    wchar_t buf[64];
    std::swprintf(buf, 64, L"%.3f", sec);
    std::wstring res = buf;
    // Ensure dot decimal even if locale changed
    std::replace(res.begin(), res.end(), L',', L'.');
    return res;
}

// Parse "HH:MM:SS.mmm", "MM:SS", or pure seconds "90.5" into seconds
inline bool ParseTimestamp(const std::wstring& input, double& outSeconds) {
    std::wstring s = TrimWide(input);
    if (s.empty()) return false;
    std::replace(s.begin(), s.end(), L',', L'.');

    std::vector<std::wstring> parts;
    std::wstringstream ss(s);
    std::wstring item;
    while (std::getline(ss, item, L':')) {
        parts.push_back(TrimWide(item));
    }
    if (parts.empty() || parts.size() > 3) return false;

    auto parseDouble = [](const std::wstring& str, double& val) -> bool {
        if (str.empty()) return false;
        wchar_t* endPtr = nullptr;
        val = std::wcstod(str.c_str(), &endPtr);
        if (endPtr == str.c_str() || *endPtr != L'\0' || !std::isfinite(val) || val < 0.0) {
            return false;
        }
        return true;
    };

    double a = 0, b = 0, c = 0;
    if (parts.size() == 1) {
        if (!parseDouble(parts[0], a)) return false;
        outSeconds = a;
        return true;
    } else if (parts.size() == 2) {
        if (!parseDouble(parts[0], a) || !parseDouble(parts[1], b)) return false;
        if (b >= 60.0) return false;
        outSeconds = a * 60.0 + b;
        return true;
    } else {
        if (!parseDouble(parts[0], a) || !parseDouble(parts[1], b) || !parseDouble(parts[2], c)) return false;
        if (b >= 60.0 || c >= 60.0) return false;
        outSeconds = a * 3600.0 + b * 60.0 + c;
        return true;
    }
}

inline std::wstring FormatFileSize(uint64_t bytes) {
    wchar_t buf[64];
    if (bytes < 1024ULL) {
        std::swprintf(buf, 64, L"%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ULL * 1024ULL) {
        std::swprintf(buf, 64, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        std::swprintf(buf, 64, L"%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        std::swprintf(buf, 64, L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    return buf;
}

inline bool AreSamePath(const std::wstring& a, const std::wstring& b) {
    std::error_code ec1, ec2;
    auto pa = std::filesystem::weakly_canonical(std::filesystem::path(a), ec1);
    auto pb = std::filesystem::weakly_canonical(std::filesystem::path(b), ec2);
    if (!ec1 && !ec2) {
        return ToLowerWide(pa.wstring()) == ToLowerWide(pb.wstring());
    }
    return ToLowerWide(a) == ToLowerWide(b);
}

inline bool IsVideoOrAudioExtension(const std::wstring& path) {
    auto ext = ToLowerWide(std::filesystem::path(path).extension().wstring());
    static const std::vector<std::wstring> kExts = {
        L".mp4", L".mkv", L".avi", L".mov", L".wmv", L".flv", L".webm", L".m4v",
        L".mpg", L".mpeg", L".ts", L".m2ts", L".mts", L".3gp", L".ogv", L".vob",
        L".mp3", L".wav", L".m4a", L".aac", L".flac", L".ogg"
    };
    return std::find(kExts.begin(), kExts.end(), ext) != kExts.end();
}

// Application executable directory and centralized runtime/DLL directory (<exeDir>\include)
inline std::wstring GetExeDirectory() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0) return L".";
    return std::filesystem::path(buf).parent_path().wstring();
}

inline std::wstring GetIncludeDirectory() {
    std::filesystem::path exeDir(GetExeDirectory());
    std::filesystem::path direct = exeDir / L"include";
    std::error_code ec;
    if (std::filesystem::exists(direct, ec)) {
        return direct.wstring();
    }
    // Support tests running from build\ subdirectory by checking parent\include
    std::filesystem::path parentInc = exeDir.parent_path() / L"include";
    if (std::filesystem::exists(parentInc, ec)) {
        return parentInc.wstring();
    }
    std::filesystem::create_directories(direct, ec);
    return direct.wstring();
}

inline std::wstring ResolveIncludePath(const std::wstring& relativeName) {
    return (std::filesystem::path(GetIncludeDirectory()) / relativeName).wstring();
}

// Registers <exeDir>\include as the primary DLL search directory and prepends it to process PATH
// so FFmpeg DLLs and any future DLLs/assets placed in include\ are loaded automatically.
inline void InitializeIncludeRuntime() {
    std::wstring incDir = GetIncludeDirectory();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(incDir), ec);

    // 1. Register include\ for LoadLibraryW / Windows DLL loader
    SetDllDirectoryW(incDir.c_str());

    using AddDllDirFn = PVOID(WINAPI*)(PCWSTR);
    if (auto pAddDllDir = reinterpret_cast<AddDllDirFn>(reinterpret_cast<void*>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "AddDllDirectory")))) {
        pAddDllDir(incDir.c_str());
    }

    // 2. Prepend include\ to process PATH so child processes & dependent DLLs resolve from include\ first
    DWORD curLen = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    std::wstring curPath;
    if (curLen > 0) {
        curPath.resize(curLen);
        DWORD copied = GetEnvironmentVariableW(L"PATH", curPath.data(), curLen);
        curPath.resize(copied);
    }
    std::wstring lowerInc = ToLowerWide(incDir);
    std::wstring lowerCur = ToLowerWide(curPath);
    if (lowerCur.find(lowerInc) == std::wstring::npos) {
        std::wstring newPath = curPath.empty() ? incDir : (incDir + L";" + curPath);
        SetEnvironmentVariableW(L"PATH", newPath.c_str());
    }
}

} // namespace videox
