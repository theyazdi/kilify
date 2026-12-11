#include "ks.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <gdiplus.h>
#include <knownfolders.h>

#include <algorithm>
#include <cstring>
#include <cwctype>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "version.lib")

namespace {

ULONG_PTR g_gdi = 0;

void EnsureGdi() {
    if (g_gdi) return;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&g_gdi, &input, nullptr) != Gdiplus::Ok) g_gdi = 0;
}

std::wstring Trim(std::wstring text) {
    while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    if (text.size() >= 2 && text.front() == L'"' && text.back() == L'"') text = text.substr(1, text.size() - 2);
    return text;
}

bool EndsWithExe(const std::wstring& path) {
    std::wstring lower = Lower(path);
    return lower.size() >= 4 && lower.compare(lower.size() - 4, 4, L".exe") == 0;
}

bool EndsWithLnk(const std::wstring& path) {
    std::wstring lower = Lower(path);
    return lower.size() >= 4 && lower.compare(lower.size() - 4, 4, L".lnk") == 0;
}

std::wstring ResolveLink(const std::wstring& path) {
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.Put())))) return L"";
    ComPtr<IPersistFile> file;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(file.Put())))) return L"";
    if (FAILED(file->Load(path.c_str(), STGM_READ))) return L"";
    wchar_t target[1024];
    if (FAILED(link->GetPath(target, 1024, nullptr, SLGP_UNCPRIORITY))) return L"";
    return target;
}

bool SeenPath(const std::vector<std::wstring>& seen, const std::wstring& key) {
    for (const auto& item : seen) if (item == key) return true;
    return false;
}

bool UninstallName(const std::wstring& name) {
    std::wstring lower = Lower(name);
    return lower.find(L"uninstall") != std::wstring::npos || lower.find(L"unins") != std::wstring::npos || name.find(L"حذف نصب") != std::wstring::npos;
}

void SortApps(std::vector<PickedApp>& rows) {
    std::sort(rows.begin(), rows.end(), [](const PickedApp& a, const PickedApp& b) {
        int name = CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE);
        if (name != CSTR_EQUAL) return name == CSTR_LESS_THAN;
        return CompareStringOrdinal(a.path.c_str(), -1, b.path.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
}

void WalkMenu(const std::wstring& dir, std::vector<PickedApp>& rows, std::vector<std::wstring>& seen) {
    WIN32_FIND_DATAW found{};
    HANDLE handle = FindFirstFileW((dir + L"\\*").c_str(), &found);
    if (handle == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0) continue;
        std::wstring full = dir + L"\\" + found.cFileName;
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            WalkMenu(full, rows, seen);
            continue;
        }
        if (!EndsWithLnk(found.cFileName)) continue;
        std::wstring base = FileNameNoExt(found.cFileName);
        if (UninstallName(base)) continue;
        std::wstring target = ResolveLink(full);
        if (!EndsWithExe(target) || !FileExists(target)) continue;
        target = FullPath(target);
        std::wstring file = Lower(FileNameOf(target));
        if (file.rfind(L"unins", 0) == 0 || file.rfind(L"uninstall", 0) == 0) continue;
        if (!DeniedReason(target).empty()) continue;
        std::wstring key = NormalizePath(target);
        if (SeenPath(seen, key)) continue;
        seen.push_back(key);
        rows.push_back({base, target, false, L""});
    } while (FindNextFileW(handle, &found));
    FindClose(handle);
}

void DrawShield(Gdiplus::Graphics& graphics, COLORREF color) {
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    Gdiplus::SolidBrush brush(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)));
    Gdiplus::Point shape[] = {{16, 2}, {29, 7}, {26, 18}, {16, 30}, {6, 18}, {3, 7}};
    graphics.FillPolygon(&brush, shape, 6);
    Gdiplus::Pen pen(Gdiplus::Color(255, 255, 255, 255), 2);
    Gdiplus::Point mark[] = {{10, 16}, {14, 21}, {22, 11}};
    graphics.DrawLines(&pen, mark, 3);
}

bool SaveShieldIco(const std::wstring& path, COLORREF color) {
    EnsureGdi();
    if (!g_gdi) return false;
    Gdiplus::Bitmap bitmap(32, 32, PixelFormat32bppARGB);
    Gdiplus::Graphics graphics(&bitmap);
    DrawShield(graphics, color);
    Gdiplus::BitmapData data{};
    Gdiplus::Rect rect(0, 0, 32, 32);
    if (bitmap.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) != Gdiplus::Ok) return false;
    const int xorBytes = 32 * 32 * 4;
    const int andBytes = 32 * 4;
    std::vector<unsigned char> pixels(xorBytes + andBytes, 0);
    for (int y = 0; y < 32; ++y) {
        const unsigned char* src = static_cast<unsigned char*>(data.Scan0) + static_cast<size_t>(y) * data.Stride;
        unsigned char* dst = pixels.data() + static_cast<size_t>(31 - y) * 32 * 4;
        memcpy(dst, src, 32 * 4);
    }
    bitmap.UnlockBits(&data);
#pragma pack(push, 1)
    struct IconDir { WORD reserved, type, count; };
    struct IconEntry { BYTE width, height, colors, reserved; WORD planes, bitCount; DWORD bytes, offset; };
    struct Bmi {
        DWORD size;
        LONG width;
        LONG height;
        WORD planes;
        WORD bitCount;
        DWORD compression;
        DWORD imageSize;
        LONG xPels;
        LONG yPels;
        DWORD used;
        DWORD important;
    };
#pragma pack(pop)
    IconDir dir{0, 1, 1};
    IconEntry entry{};
    entry.width = 32;
    entry.height = 32;
    entry.planes = 1;
    entry.bitCount = 32;
    entry.bytes = sizeof(Bmi) + xorBytes + andBytes;
    entry.offset = sizeof(IconDir) + sizeof(IconEntry);
    Bmi info{};
    info.size = sizeof(Bmi);
    info.width = 32;
    info.height = 64;
    info.planes = 1;
    info.bitCount = 32;
    info.imageSize = xorBytes + andBytes;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    WriteFile(file, &dir, sizeof(dir), &wrote, nullptr);
    WriteFile(file, &entry, sizeof(entry), &wrote, nullptr);
    WriteFile(file, &info, sizeof(info), &wrote, nullptr);
    WriteFile(file, pixels.data(), static_cast<DWORD>(pixels.size()), &wrote, nullptr);
    CloseHandle(file);
    return true;
}

}  // namespace

HICON MakeShieldIcon(COLORREF color) {
    EnsureGdi();
    if (!g_gdi) return nullptr;
    Gdiplus::Bitmap bitmap(32, 32, PixelFormat32bppARGB);
    Gdiplus::Graphics graphics(&bitmap);
    DrawShield(graphics, color);
    HICON icon = nullptr;
#ifdef __MINGW32__
    bitmap.GetHICON(&icon);
#else
    bitmap.GetHicon(&icon);
#endif
    return icon;
}

std::wstring FriendlyName(const std::wstring& path, const std::wstring& fallback) {
    DWORD handle = 0;
    DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (size) {
        std::vector<unsigned char> data(size);
        if (GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
            struct LangPage { WORD language; WORD codePage; };
            LangPage* translation = nullptr;
            UINT length = 0;
            if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translation), &length) && translation && length >= sizeof(LangPage)) {
                wchar_t query[80];
                swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\FileDescription", translation[0].language, translation[0].codePage);
                wchar_t* description = nullptr;
                UINT descLen = 0;
                if (VerQueryValueW(data.data(), query, reinterpret_cast<void**>(&description), &descLen) && description) {
                    std::wstring text = description;
                    while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
                    while (!text.empty() && iswspace(text.back())) text.pop_back();
                    if (!text.empty() && text.size() <= 80) return text;
                }
            }
        }
    }
    if (!fallback.empty()) return fallback;
    return FileNameNoExt(path);
}

std::wstring ResolveUserPath(const std::wstring& raw) {
    std::wstring path = Trim(raw);
    if (path.empty()) return L"";
    if (EndsWithLnk(path)) {
        path = ResolveLink(path);
        if (path.empty()) return L"";
    }
    if (!FileExists(path)) return L"";
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) return L"";
    if (!EndsWithExe(path)) return L"";
    return FullPath(path);
}

std::vector<PickedApp> RunningApps() {
    std::vector<PickedApp> rows;
    std::vector<std::wstring> seen;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return rows;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (!process) continue;
            wchar_t path[32768];
            DWORD count = 32768;
            BOOL ok = QueryFullProcessImageNameW(process, 0, path, &count);
            CloseHandle(process);
            if (!ok || !EndsWithExe(path)) continue;
            std::wstring full = FullPath(path);
            if (!DeniedReason(full).empty()) continue;
            std::wstring key = NormalizePath(full);
            if (SeenPath(seen, key)) continue;
            seen.push_back(key);
            rows.push_back({FileNameNoExt(full), full, false, L""});
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    SortApps(rows);
    return rows;
}

std::vector<PickedApp> StartMenuApps() {
    std::vector<PickedApp> rows;
    std::vector<std::wstring> seen;
    wchar_t common[MAX_PATH]{};
    wchar_t user[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_PROGRAMS, nullptr, SHGFP_TYPE_CURRENT, common))) WalkMenu(common, rows, seen);
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, SHGFP_TYPE_CURRENT, user))) WalkMenu(user, rows, seen);
    SortApps(rows);
    return rows;
}

void CreateDesktopShortcut(bool) {
    wchar_t* desktop = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop)) || !desktop) throw KsError(T(L"shortcutFail"));
    std::wstring linkPath = std::wstring(desktop) + L"\\KillSwitch.lnk";
    CoTaskMemFree(desktop);
    std::wstring iconPath = ExeDir() + L"\\KillSwitch.ico";
    SaveShieldIco(iconPath, RGB(47, 111, 237));
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.Put())))) throw KsError(T(L"shortcutFail"));
    std::wstring exe = ExePath();
    std::wstring dir = ExeDir();
    if (FAILED(link->SetPath(exe.c_str()))) throw KsError(T(L"shortcutFail"));
    link->SetWorkingDirectory(dir.c_str());
    link->SetDescription(L"KillSwitch");
    if (FileExists(iconPath)) link->SetIconLocation(iconPath.c_str(), 0);
    ComPtr<IPersistFile> file;
    if (FAILED(link->QueryInterface(IID_PPV_ARGS(file.Put())))) throw KsError(T(L"shortcutFail"));
    if (FAILED(file->Save(linkPath.c_str(), TRUE))) throw KsError(T(L"shortcutFail"));
}
