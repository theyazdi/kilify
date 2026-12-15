#include "ks.h"
#include "inject.h"

#include <shlwapi.h>

#pragma comment(lib, "shlwapi.lib")
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

std::wstring SupportFile(const wchar_t* name) {
    return ExeDir() + L"\\" + name;
}

std::wstring Quote(const std::wstring& path) {
    return L"\"" + path + L"\"";
}

std::wstring ParentDir(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L"";
    return path.substr(0, slash);
}

void EnablePrivilege(const wchar_t* name) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return;
    TOKEN_PRIVILEGES privileges{};
    privileges.PrivilegeCount = 1;
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(nullptr, name, &privileges.Privileges[0].Luid)) {
        AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
    }
    CloseHandle(token);
}

HANDLE DuplicatePrimary(HANDLE token) {
    HANDLE primary = nullptr;
    if (!DuplicateTokenEx(token, TOKEN_ASSIGN_PRIMARY | TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID,
            nullptr, SecurityImpersonation, TokenPrimary, &primary)) {
        Log(L"clock token duplicate failed " + std::to_wstring(GetLastError()));
        return nullptr;
    }
    return primary;
}

HANDLE UnelevatedToken() {
    HANDLE current = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &current)) return nullptr;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (!GetTokenInformation(current, TokenElevation, &elevation, sizeof(elevation), &size) || !elevation.TokenIsElevated) {
        CloseHandle(current);
        return nullptr;
    }
    CloseHandle(current);

    DWORD shellPid = 0;
    HWND shellWindow = GetShellWindow();
    if (shellWindow) GetWindowThreadProcessId(shellWindow, &shellPid);
    if (shellPid) {
        HANDLE shell = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, shellPid);
        HANDLE token = nullptr;
        if (shell && OpenProcessToken(shell, TOKEN_DUPLICATE, &token)) {
            if (shell) CloseHandle(shell);
            HANDLE primary = DuplicatePrimary(token);
            CloseHandle(token);
            if (primary) return primary;
        } else {
            if (shell) CloseHandle(shell);
            Log(L"clock shell token failed " + std::to_wstring(GetLastError()));
        }
    }

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &current)) return nullptr;
    TOKEN_LINKED_TOKEN linked{};
    if (!GetTokenInformation(current, TokenLinkedToken, &linked, sizeof(linked), &size) || !linked.LinkedToken) {
        CloseHandle(current);
        Log(L"clock linked token failed " + std::to_wstring(GetLastError()));
        return nullptr;
    }
    CloseHandle(current);
    HANDLE primary = DuplicatePrimary(linked.LinkedToken);
    CloseHandle(linked.LinkedToken);
    return primary;
}

std::wstring ExpandDisplay(const std::wstring& value) {
    if (!value.empty() && value[0] == L'@') {
        wchar_t text[512];
        if (SUCCEEDED(SHLoadIndirectString(value.c_str(), text, 512, nullptr)) && text[0]) return text;
    }
    return value;
}

bool ReadMachine(const std::wstring& path, WORD* machine) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    IMAGE_DOS_HEADER dos{};
    DWORD got = 0;
    BOOL ok = ReadFile(file, &dos, sizeof(dos), &got, nullptr);
    if (!ok || got < sizeof(dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) {
        CloseHandle(file);
        return false;
    }
    if (SetFilePointer(file, dos.e_lfanew, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER) {
        CloseHandle(file);
        return false;
    }
    DWORD signature = 0;
    IMAGE_FILE_HEADER header{};
    ok = ReadFile(file, &signature, sizeof(signature), &got, nullptr);
    ok = ok && signature == IMAGE_NT_SIGNATURE && ReadFile(file, &header, sizeof(header), &got, nullptr);
    CloseHandle(file);
    if (!ok) return false;
    *machine = header.Machine;
    return true;
}

std::vector<wchar_t> EnvironmentFor(const std::wstring& zone, const std::wstring& dll32, const std::wstring& dll64) {
    std::vector<wchar_t> block;
    wchar_t* current = GetEnvironmentStringsW();
    if (current) {
        const wchar_t* cursor = current;
        while (*cursor) {
            size_t length = wcslen(cursor);
            if (wcsncmp(cursor, L"KSCLOCK_", 8) != 0 && wcsncmp(cursor, L"MOZ_DISABLE_DLL_BLOCKLIST=", 26) != 0) {
                block.insert(block.end(), cursor, cursor + length + 1);
            }
            cursor += length + 1;
        }
        FreeEnvironmentStringsW(current);
    }
    auto add = [&](const std::wstring& line) {
        block.insert(block.end(), line.begin(), line.end());
        block.push_back(L'\0');
    };
    add(L"KSCLOCK_TZ=" + zone);
    add(L"KSCLOCK_DLL32=" + dll32);
    add(L"KSCLOCK_DLL64=" + dll64);
    add(L"MOZ_DISABLE_DLL_BLOCKLIST=1");
    block.push_back(L'\0');
    return block;
}

std::wstring InjectText(InjectCode code) {
    switch (code) {
    case InjectCode::Ok: return L"";
    case InjectCode::Bitness: return T(L"clockBitness");
    case InjectCode::Image: return T(L"clockImage");
    case InjectCode::Cave: return T(L"clockCave");
    case InjectCode::Entry: return T(L"clockInject");
    default: return T(L"clockInject");
    }
}

InjectCode RunHelper(HANDLE process, const std::wstring& helper, const std::wstring& dll) {
    SetHandleInformation(process, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    std::wstring command = Quote(helper) + L" --handle " + std::to_wstring(reinterpret_cast<uintptr_t>(process)) + L" --dll " + Quote(dll);
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(0);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(helper.c_str(), buffer.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info)) {
        SetHandleInformation(process, HANDLE_FLAG_INHERIT, 0);
        return InjectCode::Api;
    }
    WaitForSingleObject(info.hProcess, 20000);
    DWORD exitCode = static_cast<DWORD>(InjectCode::Api);
    GetExitCodeProcess(info.hProcess, &exitCode);
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    SetHandleInformation(process, HANDLE_FLAG_INHERIT, 0);
    if (exitCode == STILL_ACTIVE) return InjectCode::Api;
    return static_cast<InjectCode>(exitCode);
}

bool LookupDynamic(const std::wstring& key, DYNAMIC_TIME_ZONE_INFORMATION* out) {
    if (!out || key.empty() || key.size() >= 128) return false;
    HKEY sub = nullptr;
    std::wstring path = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\" + key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ, &sub) != ERROR_SUCCESS) return false;
    struct RegistryTzi {
        LONG Bias;
        LONG StandardBias;
        LONG DaylightBias;
        SYSTEMTIME StandardDate;
        SYSTEMTIME DaylightDate;
    } tzi{};
    DWORD bytes = sizeof(tzi);
    DWORD type = 0;
    LONG status = RegQueryValueExW(sub, L"TZI", nullptr, &type, reinterpret_cast<BYTE*>(&tzi), &bytes);
    wchar_t standard[128] = {};
    wchar_t daylight[128] = {};
    DWORD nameBytes = sizeof(standard);
    RegQueryValueExW(sub, L"Std", nullptr, nullptr, reinterpret_cast<BYTE*>(standard), &nameBytes);
    nameBytes = sizeof(daylight);
    RegQueryValueExW(sub, L"Dlt", nullptr, nullptr, reinterpret_cast<BYTE*>(daylight), &nameBytes);
    RegCloseKey(sub);
    if (status != ERROR_SUCCESS || type != REG_BINARY || bytes != sizeof(tzi)) return false;
    DYNAMIC_TIME_ZONE_INFORMATION info{};
    info.Bias = tzi.Bias;
    info.StandardBias = tzi.StandardBias;
    info.DaylightBias = tzi.DaylightBias;
    info.StandardDate = tzi.StandardDate;
    info.DaylightDate = tzi.DaylightDate;
    wcsncpy_s(info.StandardName, standard, _TRUNCATE);
    wcsncpy_s(info.DaylightName, daylight, _TRUNCATE);
    wcsncpy_s(info.TimeZoneKeyName, key.c_str(), _TRUNCATE);
    *out = info;
    return true;
}

const std::vector<ZoneChoice>& CachedZones() {
    static std::vector<ZoneChoice> rows;
    static bool loaded = false;
    if (loaded && !rows.empty()) return rows;
    rows = TimeZones();
    loaded = true;
    return rows;
}

std::string ReadPipe(HANDLE pipe) {
    std::string text;
    char buffer[512];
    DWORD got = 0;
    while (ReadFile(pipe, buffer, sizeof(buffer), &got, nullptr) && got) text.append(buffer, got);
    return text;
}

bool LineValue(const std::string& text, const char* key, std::string* value) {
    std::string needle = std::string(key) + "=";
    size_t pos = text.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    size_t end = text.find('\n', pos);
    *value = text.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    while (!value->empty() && (value->back() == '\r' || value->back() == ' ')) value->pop_back();
    return true;
}

std::wstring TempFile(const wchar_t* name) {
    wchar_t dir[MAX_PATH];
    DWORD count = GetTempPathW(MAX_PATH, dir);
    if (!count || count >= MAX_PATH) return name;
    return std::wstring(dir) + name;
}

std::string ReadUtf8File(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    std::string text;
    char buffer[512];
    DWORD got = 0;
    while (ReadFile(file, buffer, sizeof(buffer), &got, nullptr) && got) text.append(buffer, got);
    CloseHandle(file);
    return text;
}

}  // namespace

std::vector<ZoneChoice> TimeZones() {
    std::vector<ZoneChoice> rows;
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones", 0, KEY_READ, &root) != ERROR_SUCCESS) return rows;
    DWORD count = 0;
    RegQueryInfoKeyW(root, nullptr, nullptr, nullptr, &count, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    for (DWORD index = 0; index < count; ++index) {
        wchar_t name[128];
        DWORD nameLength = 128;
        if (RegEnumKeyExW(root, index, name, &nameLength, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) continue;
        HKEY sub = nullptr;
        if (RegOpenKeyExW(root, name, 0, KEY_READ, &sub) != ERROR_SUCCESS) continue;
        wchar_t display[512];
        DWORD bytes = sizeof(display);
        DWORD type = 0;
        display[0] = 0;
        if (RegQueryValueExW(sub, L"Display", nullptr, &type, reinterpret_cast<BYTE*>(display), &bytes) != ERROR_SUCCESS || type != REG_SZ) {
            wcscpy_s(display, name);
        }
        RegCloseKey(sub);
        ZoneChoice zone;
        zone.key = name;
        zone.display = ExpandDisplay(display);
        if (zone.display.empty()) zone.display = zone.key;
        rows.push_back(std::move(zone));
    }
    RegCloseKey(root);
    std::sort(rows.begin(), rows.end(), [](const ZoneChoice& a, const ZoneChoice& b) {
        auto rank = [](const std::wstring& key) {
            if (key == L"Arabian Standard Time") return 0;
            if (key == L"GMT Standard Time") return 1;
            if (key == L"W. Europe Standard Time") return 2;
            return 3;
        };
        int left = rank(a.key);
        int right = rank(b.key);
        if (left != right) return left < right;
        return CompareStringOrdinal(a.display.c_str(), -1, b.display.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    return rows;
}

std::wstring ZoneLabel(const std::wstring& key) {
    if (key.empty()) return T(L"zoneUnset");
    for (const ZoneChoice& zone : CachedZones()) {
        if (IeEquals(zone.key, key)) return zone.display;
    }
    return key;
}

bool ZoneLocalTime(const std::wstring& key, SYSTEMTIME* local) {
    if (!local || key.empty()) return false;
    DYNAMIC_TIME_ZONE_INFORMATION dynamic{};
    if (!LookupDynamic(key, &dynamic)) return false;
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    TIME_ZONE_INFORMATION rules{};
    if (!GetTimeZoneInformationForYear(utc.wYear, &dynamic, &rules)) return false;
    return SystemTimeToTzSpecificLocalTime(&rules, &utc, local) == TRUE;
}

std::wstring ClockBlockReason(const std::wstring& path) {
    if (path.empty()) return T(L"denyEmpty");
    if (IeEquals(FullPath(path), ExePath())) return T(L"clockDenySelf");
    std::wstring name = Lower(FileNameOf(path));
    static const wchar_t* denied[] = {
        L"explorer.exe", L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"wt.exe",
        L"svchost.exe", L"lsass.exe", L"csrss.exe", L"wininit.exe", L"services.exe",
        L"smss.exe", L"winlogon.exe", L"dwm.exe", L"sihost.exe", L"taskhostw.exe",
        L"dllhost.exe", L"conhost.exe", L"rundll32.exe", L"openvpn.exe", L"ksclock32.exe", L"ksclock64.exe"
    };
    for (const wchar_t* item : denied) {
        if (name == item) return Format(T(L"clockDeny"), name);
    }
    return L"";
}

bool ClockAlreadyRunning(const std::wstring& path) {
    std::wstring want = Lower(FullPath(path));
    if (want.empty()) return false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snap, &entry)) {
        do {
            if (entry.th32ProcessID == GetCurrentProcessId()) continue;
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (!process) continue;
            wchar_t image[32768];
            DWORD count = 32768;
            BOOL ok = QueryFullProcessImageNameW(process, 0, image, &count);
            CloseHandle(process);
            if (ok && Lower(FullPath(image)) == want) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return found;
}

std::wstring LaunchWithZone(const std::wstring& path, const std::wstring& zone, HANDLE stdOut, HANDLE* processOut, const wchar_t* arguments) {
    if (processOut) *processOut = nullptr;
    if (path.empty() || !FileExists(path)) return T(L"clockMissing");
    if (zone.empty()) return T(L"clockNeedZone");
    WORD machine = 0;
    if (!ReadMachine(path, &machine)) return T(L"clockImage");
    bool is32 = machine == IMAGE_FILE_MACHINE_I386;
    bool is64 = machine == IMAGE_FILE_MACHINE_AMD64;
    if (!is32 && !is64) return T(L"clockImage");
    std::wstring dll64 = SupportFile(L"ksclock64.dll");
    std::wstring dll32 = SupportFile(L"ksclock32.dll");
    std::wstring helper32 = SupportFile(L"ksclock32.exe");
    std::wstring helper64 = SupportFile(L"ksclock64.exe");
    std::wstring dll = is32 ? dll32 : dll64;
    if (!FileExists(dll)) return Format(T(L"clockNoDll"), dll);
    if (is32 && !FileExists(helper32)) return T(L"clockBitness");
    std::vector<wchar_t> environment = EnvironmentFor(zone, dll32, dll64);
    std::wstring command = Quote(path);
    if (arguments && arguments[0]) {
        command += L" ";
        command += arguments;
    }
    std::vector<wchar_t> commandBuffer(command.begin(), command.end());
    commandBuffer.push_back(0);
    std::wstring directory = ParentDir(path);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    HANDLE nul = nullptr;
    if (stdOut) {
        SetHandleInformation(stdOut, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (nul) SetHandleInformation(nul, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = nul ? nul : GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = stdOut;
        startup.hStdError = stdOut;
    }
    PROCESS_INFORMATION info{};
    wchar_t desktop[] = L"winsta0\\default";
    HANDLE user = UnelevatedToken();
    bool medium = false;
    BOOL created = FALSE;
    if (user) {
        EnablePrivilege(L"SeAssignPrimaryTokenPrivilege");
        EnablePrivilege(L"SeIncreaseQuotaPrivilege");
        EnablePrivilege(L"SeImpersonatePrivilege");
        const wchar_t* workDir = directory.empty() ? nullptr : directory.c_str();
        struct Attempt {
            bool tokenApi;
            bool useDesktop;
            bool useDir;
        };
        const Attempt attempts[] = {
            {true, true, true},
            {true, true, false},
            {true, false, true},
            {true, false, false},
            {false, true, true},
            {false, false, false},
        };
        for (const Attempt& attempt : attempts) {
            info = {};
            startup.lpDesktop = attempt.useDesktop ? desktop : nullptr;
            if (attempt.tokenApi) {
                created = CreateProcessWithTokenW(user, 0, path.c_str(), commandBuffer.data(), CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
                    environment.data(), attempt.useDir ? workDir : nullptr, &startup, &info);
            } else {
                created = CreateProcessAsUserW(user, path.c_str(), commandBuffer.data(), nullptr, nullptr, stdOut != nullptr,
                    CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, environment.data(), attempt.useDir ? workDir : nullptr, &startup, &info);
            }
            if (created) break;
            Log(L"clock medium try failed " + std::to_wstring(attempt.tokenApi) + std::to_wstring(attempt.useDesktop) + std::to_wstring(attempt.useDir)
                + L" err=" + std::to_wstring(GetLastError()));
        }
        medium = created == TRUE;
        CloseHandle(user);
    }
    if (!created) {
        startup.lpDesktop = nullptr;
        created = CreateProcessW(path.c_str(), commandBuffer.data(), nullptr, nullptr, stdOut != nullptr, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
            environment.data(), directory.empty() ? nullptr : directory.c_str(), &startup, &info);
    }
    if (nul) CloseHandle(nul);
    if (!created) return T(L"clockStart");
    InjectCode code = is64 ? InstallClockLoader(info.hProcess, info.hThread, dll64) : RunHelper(info.hProcess, helper32, dll32);
    if (code != InjectCode::Ok) {
        TerminateProcess(info.hProcess, 1);
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
        std::wstring text = InjectText(code);
        Log(L"clock launch failed " + std::to_wstring(static_cast<int>(code)) + L" " + path);
        return text.empty() ? T(L"clockInject") : text;
    }
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
    if (processOut) *processOut = info.hProcess;
    else CloseHandle(info.hProcess);
    Log(L"clock launch " + zone + (medium ? L" medium " : L" ") + path);
    return L"";
}

int RunClockSelfTest() {
    std::wstring reportPath = ExeDir() + L"\\clock-self-test.txt";
    FILE* report = nullptr;
    _wfopen_s(&report, reportPath.c_str(), L"w");
    int failed = 0;
    auto check = [&](const char* name, bool ok) {
        const char* line = ok ? "PASS  " : "FAIL  ";
        std::string text = std::string(line) + name;
        printf("%s\n", text.c_str());
        fflush(stdout);
        if (report) fprintf(report, "%s\n", text.c_str());
        if (!ok) ++failed;
    };
    DeleteFileW(TempFile(L"ksclock-inject.log").c_str());
    DeleteFileW(TempFile(L"ksclock.log").c_str());
    std::vector<ZoneChoice> zones = TimeZones();
    auto has = [&](const wchar_t* key) {
        for (const ZoneChoice& zone : zones) if (zone.key == key) return true;
        return false;
    };
    check("zone list has UAE", has(L"Arabian Standard Time"));
    check("zone list has UK", has(L"GMT Standard Time"));
    check("zone list has Germany", has(L"W. Europe Standard Time"));

    Paths savedPaths = g_paths;
    Config savedConfig = g_config;
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring root = std::wstring(temp) + L"KillSwitchClockTest";
    CreateDirectoryW(root.c_str(), nullptr);
    SetPaths(root);
    g_config = DefaultConfig();
    g_config.clocks.push_back({L"1", L"حسابداری", L"C:\\Apps\\Account.exe", L"Arabian Standard Time"});
    g_config.clocks.push_back({L"2", L"Bank", L"C:\\Apps\\Bank.exe", L"GMT Standard Time"});
    bool saved = false;
    try {
        SaveConfig();
        Config again = ReadConfig();
        saved = again.clocks.size() == 2 && again.clocks[0].zone == L"Arabian Standard Time" && again.clocks[1].name == L"Bank";
    } catch (...) {
        saved = false;
    }
    g_config = savedConfig;
    g_paths = savedPaths;
    check("clock config roundtrip", saved);

    auto runProbe = [&](const std::wstring& probe, const char* label) {
        if (!FileExists(probe)) {
            check(label, false);
            return;
        }
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        HANDLE read = nullptr;
        HANDLE write = nullptr;
        if (!CreatePipe(&read, &write, &security, 0)) {
            check(label, false);
            return;
        }
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        HANDLE process = nullptr;
        std::wstring error = LaunchWithZone(probe, L"Arabian Standard Time", write, &process, L"--spawn");
        CloseHandle(write);
        if (!error.empty() || !process) {
            if (process) CloseHandle(process);
            CloseHandle(read);
            std::string narrow = Utf8FromWide(error);
            printf("  %s\n", narrow.c_str());
            check(label, false);
            return;
        }
        WaitForSingleObject(process, 20000);
        DWORD exitCode = 0;
        GetExitCodeProcess(process, &exitCode);
        if (exitCode == STILL_ACTIVE) TerminateProcess(process, 1);
        CloseHandle(process);
        std::string output = ReadPipe(read);
        CloseHandle(read);
        if (report) fprintf(report, "%s\n", output.c_str());
        printf("%s\n", output.c_str());
        std::string key;
        std::string delta;
        std::string utc;
        std::string childKey;
        std::string childDelta;
        bool ok = LineValue(output, "key", &key) && key == "Arabian Standard Time";
        ok = ok && LineValue(output, "delta", &delta) && delta == "240";
        ok = ok && LineValue(output, "utc", &utc);
        ok = ok && LineValue(output, "childkey", &childKey) && childKey == "Arabian Standard Time";
        ok = ok && LineValue(output, "childdelta", &childDelta) && childDelta == "240";
        if (ok) {
            unsigned long long probeUtc = strtoull(utc.c_str(), nullptr, 10);
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            ULARGE_INTEGER host{};
            host.LowPart = now.dwLowDateTime;
            host.HighPart = now.dwHighDateTime;
            long long diff = static_cast<long long>(host.QuadPart) - static_cast<long long>(probeUtc);
            if (diff < 0) diff = -diff;
            ok = diff < 5LL * 10000000LL;
        }
        check(label, ok);
    };

    std::wstring probe64 = SupportFile(L"clockprobe.exe");
    runProbe(probe64, "64-bit app sees UAE time");
    std::wstring probe32 = SupportFile(L"clockprobe32.exe");
    if (FileExists(probe32)) runProbe(probe32, "32-bit app sees UAE time");
    else {
        printf("SKIP  32-bit probe was not built\n");
        if (report) fprintf(report, "SKIP  32-bit probe was not built\n");
    }

    if (failed) {
        std::string injectLog = ReadUtf8File(TempFile(L"ksclock-inject.log"));
        std::string clockLog = ReadUtf8File(TempFile(L"ksclock.log"));
        printf("--- inject log ---\n%s\n--- clock log ---\n%s\n", injectLog.c_str(), clockLog.c_str());
        if (report) fprintf(report, "--- inject log ---\n%s\n--- clock log ---\n%s\n", injectLog.c_str(), clockLog.c_str());
    }
    if (report) fclose(report);
    return failed ? 1 : 0;
}
