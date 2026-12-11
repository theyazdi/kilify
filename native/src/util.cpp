#include "ks.h"

#include <objbase.h>
#include <shellapi.h>

#include <cwchar>
#include <vector>

KsError::KsError(std::wstring text)
    : std::runtime_error("KillSwitch"), message(std::move(text)) {}

Paths g_paths;
Config g_config;
Plan g_plan;
std::wstring g_lastError;
std::wstring g_lastSignature;
ULONGLONG g_nextSync = 0;
HINSTANCE g_inst = nullptr;

static std::wstring ReplaceAll(std::wstring text, const wchar_t* token, const std::wstring& value) {
    const size_t n = wcslen(token);
    size_t at = 0;
    while ((at = text.find(token, at)) != std::wstring::npos) {
        text.replace(at, n, value);
        at += value.size();
    }
    return text;
}

std::wstring Format(std::wstring pattern, const std::wstring& a, const std::wstring& b) {
    pattern = ReplaceAll(std::move(pattern), L"{0}", a);
    pattern = ReplaceAll(std::move(pattern), L"{1}", b);
    return pattern;
}

std::wstring Join(const std::vector<std::wstring>& parts, const wchar_t* sep) {
    std::wstring out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += sep;
        out += parts[i];
    }
    return out;
}

std::wstring Lower(std::wstring value) {
    for (auto& ch : value) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return value;
}

bool IeEquals(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool FileExists(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES;
}

std::wstring FileNameOf(const std::wstring& path) {
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return path;
    return path.substr(slash + 1);
}

std::wstring FileNameNoExt(const std::wstring& path) {
    std::wstring name = FileNameOf(path);
    const auto dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0) return name;
    return name.substr(0, dot);
}

static std::wstring StripExtended(std::wstring path) {
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) return L"\\\\" + path.substr(8);
    if (path.rfind(L"\\\\?\\", 0) == 0) return path.substr(4);
    return path;
}

std::wstring FullPath(const std::wstring& path) {
    std::wstring raw = StripExtended(path);
    DWORD need = GetFullPathNameW(raw.c_str(), 0, nullptr, nullptr);
    if (!need) return raw;
    std::wstring out(need, L'\0');
    DWORD wrote = GetFullPathNameW(raw.c_str(), need, out.data(), nullptr);
    if (!wrote) return raw;
    out.resize(wrote);
    while (!out.empty() && (out.back() == L'\\' || out.back() == L'/')) out.pop_back();
    return out;
}

std::wstring NormalizePath(const std::wstring& path) {
    return Lower(FullPath(path));
}

std::wstring ExePath() {
    std::wstring buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (!n) return L"";
    buf.resize(n);
    return buf;
}

std::wstring ExeDir() {
    std::wstring path = ExePath();
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return path;
    return path.substr(0, slash);
}

std::wstring NewId() {
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) return std::to_wstring(GetTickCount64());
    wchar_t text[64];
    swprintf_s(text, L"%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        id.Data1, id.Data2, id.Data3,
        id.Data4[0], id.Data4[1], id.Data4[2], id.Data4[3],
        id.Data4[4], id.Data4[5], id.Data4[6], id.Data4[7]);
    return text;
}

std::wstring HResultText(HRESULT hr) {
    wchar_t hex[16];
    swprintf_s(hex, L"0x%08X", static_cast<unsigned>(hr));
    wchar_t* msg = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, static_cast<DWORD>(hr), 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::wstring out = hex;
    if (n && msg) {
        out += L" ";
        out += msg;
        LocalFree(msg);
    }
    while (!out.empty() && (out.back() == L'\r' || out.back() == L'\n' || out.back() == L' ')) out.pop_back();
    return out;
}

std::wstring WideFromUtf8(const std::string& bytes) {
    if (bytes.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), out.data(), n);
    return out;
}

std::string Utf8FromWide(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

static HANDLE g_mutex = nullptr;
static bool g_ownMutex = false;

bool AcquireAppMutex() {
    if (!g_mutex) g_mutex = CreateMutexW(nullptr, FALSE, L"Local\\KS-KillSwitch-UI");
    if (!g_mutex) return true;
    DWORD wait = WaitForSingleObject(g_mutex, 0);
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
        g_ownMutex = true;
        return true;
    }
    return false;
}

void ReleaseAppMutex() {
    if (g_ownMutex && g_mutex) {
        ReleaseMutex(g_mutex);
        g_ownMutex = false;
    }
}

bool RelaunchElevated(bool background, bool removeAll) {
    std::wstring args;
    if (background) args += L"--background ";
    if (removeAll) args += L"--remove-all";
    std::wstring exe = ExePath();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = args.empty() ? nullptr : args.c_str();
    info.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&info) == TRUE;
}
