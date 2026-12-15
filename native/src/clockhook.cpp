#include "inject.h"

#include "MinHook.h"

#include <cstring>
#include <string>
#include <vector>

namespace {

wchar_t g_zone[128] = {};
std::wstring g_dir;
DYNAMIC_TIME_ZONE_INFORMATION g_zoneInfo{};
TIME_ZONE_INFORMATION g_rules{};
USHORT g_year = 0;
bool g_ready = false;
thread_local int g_depth = 0;

using GetYearFn = BOOL(WINAPI*)(USHORT, PDYNAMIC_TIME_ZONE_INFORMATION, LPTIME_ZONE_INFORMATION);
using GetLocalFn = void(WINAPI*)(LPSYSTEMTIME);
using GetZoneFn = DWORD(WINAPI*)(LPTIME_ZONE_INFORMATION);
using GetDynamicFn = DWORD(WINAPI*)(PDYNAMIC_TIME_ZONE_INFORMATION);
using SysToLocalFn = BOOL(WINAPI*)(const TIME_ZONE_INFORMATION*, const SYSTEMTIME*, LPSYSTEMTIME);
using LocalToSysFn = BOOL(WINAPI*)(const TIME_ZONE_INFORMATION*, const SYSTEMTIME*, LPSYSTEMTIME);
using SysToLocalExFn = BOOL(WINAPI*)(const DYNAMIC_TIME_ZONE_INFORMATION*, const SYSTEMTIME*, LPSYSTEMTIME);
using LocalToSysExFn = BOOL(WINAPI*)(const DYNAMIC_TIME_ZONE_INFORMATION*, const SYSTEMTIME*, LPSYSTEMTIME);
using FileToLocalFn = BOOL(WINAPI*)(const FILETIME*, LPFILETIME);
using LocalToFileFn = BOOL(WINAPI*)(const FILETIME*, LPFILETIME);
using CreateWFn = BOOL(WINAPI*)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
using CreateAFn = BOOL(WINAPI*)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);

GetYearFn RealGetYear = nullptr;
GetLocalFn RealGetLocal = nullptr;
GetZoneFn RealGetZone = nullptr;
GetDynamicFn RealGetDynamic = nullptr;
SysToLocalFn RealSysToLocal = nullptr;
LocalToSysFn RealLocalToSys = nullptr;
SysToLocalExFn RealSysToLocalEx = nullptr;
LocalToSysExFn RealLocalToSysEx = nullptr;
FileToLocalFn RealFileToLocal = nullptr;
LocalToFileFn RealLocalToFile = nullptr;
CreateWFn RealCreateW = nullptr;
CreateAFn RealCreateA = nullptr;

void Trace(const std::wstring& line) {
    wchar_t dir[MAX_PATH];
    DWORD count = GetTempPathW(MAX_PATH, dir);
    if (!count || count >= MAX_PATH) return;
    std::wstring path = std::wstring(dir) + L"ksclock.log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    std::wstring text = line + L"\r\n";
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (bytes > 0) {
        std::string utf8(static_cast<size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), utf8.data(), bytes, nullptr, nullptr);
        DWORD wrote = 0;
        WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
    }
    CloseHandle(file);
}

struct RegistryTzi {
    LONG Bias;
    LONG StandardBias;
    LONG DaylightBias;
    SYSTEMTIME StandardDate;
    SYSTEMTIME DaylightDate;
};

void CopyZoneName(wchar_t* dest, size_t capacity, const wchar_t* source) {
    size_t index = 0;
    if (source) {
        while (source[index] && index + 1 < capacity) {
            dest[index] = source[index];
            ++index;
        }
    }
    if (capacity) dest[index] = 0;
}

bool FindZone(const wchar_t* key, DYNAMIC_TIME_ZONE_INFORMATION* out) {
    if (!out || !key || !key[0] || wcslen(key) >= 128) return false;
    std::wstring path = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\";
    path += key;
    HKEY sub = nullptr;
    LONG opened = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ, &sub);
    if (opened != ERROR_SUCCESS) {
        Trace(L"zone open " + std::to_wstring(opened));
        return false;
    }
    RegistryTzi tzi{};
    DWORD bytes = sizeof(tzi);
    DWORD type = 0;
    LONG status = RegQueryValueExW(sub, L"TZI", nullptr, &type, reinterpret_cast<BYTE*>(&tzi), &bytes);
    wchar_t standard[128] = {};
    wchar_t daylight[128] = {};
    DWORD nameBytes = sizeof(standard);
    if (RegQueryValueExW(sub, L"Std", nullptr, nullptr, reinterpret_cast<BYTE*>(standard), &nameBytes) != ERROR_SUCCESS) standard[0] = 0;
    nameBytes = sizeof(daylight);
    if (RegQueryValueExW(sub, L"Dlt", nullptr, nullptr, reinterpret_cast<BYTE*>(daylight), &nameBytes) != ERROR_SUCCESS) daylight[0] = 0;
    DWORD disabled = 0;
    DWORD disabledBytes = sizeof(disabled);
    DWORD disabledType = 0;
    if (RegQueryValueExW(sub, L"DynamicDaylightTimeDisabled", nullptr, &disabledType, reinterpret_cast<BYTE*>(&disabled), &disabledBytes) != ERROR_SUCCESS || disabledType != REG_DWORD) {
        disabled = 0;
    }
    RegCloseKey(sub);
    if (status != ERROR_SUCCESS || type != REG_BINARY || bytes != sizeof(tzi)) {
        Trace(L"zone tzi " + std::to_wstring(status) + L" bytes=" + std::to_wstring(bytes));
        return false;
    }
    DYNAMIC_TIME_ZONE_INFORMATION info{};
    info.Bias = tzi.Bias;
    info.StandardBias = tzi.StandardBias;
    info.DaylightBias = tzi.DaylightBias;
    info.StandardDate = tzi.StandardDate;
    info.DaylightDate = tzi.DaylightDate;
    CopyZoneName(info.StandardName, 32, standard);
    CopyZoneName(info.DaylightName, 32, daylight);
    CopyZoneName(info.TimeZoneKeyName, 128, key);
    info.DynamicDaylightTimeDisabled = disabled ? TRUE : FALSE;
    *out = info;
    return true;
}

void RulesFromZone(const DYNAMIC_TIME_ZONE_INFORMATION& zone, TIME_ZONE_INFORMATION* rules) {
    rules->Bias = zone.Bias;
    memcpy(rules->StandardName, zone.StandardName, sizeof(rules->StandardName));
    rules->StandardDate = zone.StandardDate;
    rules->StandardBias = zone.StandardBias;
    memcpy(rules->DaylightName, zone.DaylightName, sizeof(rules->DaylightName));
    rules->DaylightDate = zone.DaylightDate;
    rules->DaylightBias = zone.DaylightBias;
}

void EnsureYear() {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    if (g_year == utc.wYear && g_year != 0) return;
    if (!RealGetYear) return;
    DYNAMIC_TIME_ZONE_INFORMATION copy = g_zoneInfo;
    TIME_ZONE_INFORMATION rules{};
    if (RealGetYear(utc.wYear, &copy, &rules)) {
        g_rules = rules;
        g_year = utc.wYear;
    }
}

DWORD ZoneId() {
    EnsureYear();
    if (g_rules.StandardDate.wMonth == 0) return TIME_ZONE_ID_UNKNOWN;
    SYSTEMTIME utc{};
    SYSTEMTIME local{};
    GetSystemTime(&utc);
    if (!RealSysToLocal || !RealSysToLocal(&g_rules, &utc, &local)) return TIME_ZONE_ID_UNKNOWN;
    FILETIME rawUtc{};
    FILETIME rawLocal{};
    if (!SystemTimeToFileTime(&utc, &rawUtc) || !SystemTimeToFileTime(&local, &rawLocal)) return TIME_ZONE_ID_STANDARD;
    ULARGE_INTEGER left{};
    ULARGE_INTEGER right{};
    left.LowPart = rawUtc.dwLowDateTime;
    left.HighPart = rawUtc.dwHighDateTime;
    right.LowPart = rawLocal.dwLowDateTime;
    right.HighPart = rawLocal.dwHighDateTime;
    LONG minutes = static_cast<LONG>((static_cast<LONGLONG>(left.QuadPart) - static_cast<LONGLONG>(right.QuadPart)) / (10000000LL * 60));
    LONG daylight = g_rules.Bias + g_rules.DaylightBias;
    LONG standard = g_rules.Bias + g_rules.StandardBias;
    if (daylight != standard && minutes == daylight) return TIME_ZONE_ID_DAYLIGHT;
    return TIME_ZONE_ID_STANDARD;
}

void WINAPI HookGetLocal(LPSYSTEMTIME out) {
    if (!out) return;
    if (!g_ready || !RealSysToLocal) {
        if (RealGetLocal) RealGetLocal(out);
        return;
    }
    EnsureYear();
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    if (!RealSysToLocal(&g_rules, &utc, out) && RealGetLocal) RealGetLocal(out);
}

DWORD WINAPI HookGetZone(LPTIME_ZONE_INFORMATION out) {
    if (!out) return TIME_ZONE_ID_INVALID;
    if (!g_ready) return RealGetZone ? RealGetZone(out) : TIME_ZONE_ID_INVALID;
    EnsureYear();
    *out = g_rules;
    return ZoneId();
}

DWORD WINAPI HookGetDynamic(PDYNAMIC_TIME_ZONE_INFORMATION out) {
    if (!out) return TIME_ZONE_ID_INVALID;
    if (!g_ready) return RealGetDynamic ? RealGetDynamic(out) : TIME_ZONE_ID_INVALID;
    *out = g_zoneInfo;
    return ZoneId();
}

BOOL WINAPI HookGetYear(USHORT year, PDYNAMIC_TIME_ZONE_INFORMATION zone, LPTIME_ZONE_INFORMATION out) {
    if (!RealGetYear) return FALSE;
    DYNAMIC_TIME_ZONE_INFORMATION copy{};
    if (g_ready && !zone) {
        copy = g_zoneInfo;
        zone = &copy;
    }
    return RealGetYear(year, zone, out);
}

BOOL WINAPI HookSysToLocal(const TIME_ZONE_INFORMATION* zone, const SYSTEMTIME* utc, LPSYSTEMTIME local) {
    if (!RealSysToLocal) return FALSE;
    if (g_ready && !zone) {
        EnsureYear();
        zone = &g_rules;
    }
    return RealSysToLocal(zone, utc, local);
}

BOOL WINAPI HookLocalToSys(const TIME_ZONE_INFORMATION* zone, const SYSTEMTIME* local, LPSYSTEMTIME utc) {
    if (!RealLocalToSys) return FALSE;
    if (g_ready && !zone) {
        EnsureYear();
        zone = &g_rules;
    }
    return RealLocalToSys(zone, local, utc);
}

BOOL WINAPI HookSysToLocalEx(const DYNAMIC_TIME_ZONE_INFORMATION* zone, const SYSTEMTIME* utc, LPSYSTEMTIME local) {
    if (!RealSysToLocalEx) return FALSE;
    if (g_ready && !zone) zone = &g_zoneInfo;
    return RealSysToLocalEx(zone, utc, local);
}

BOOL WINAPI HookLocalToSysEx(const DYNAMIC_TIME_ZONE_INFORMATION* zone, const SYSTEMTIME* local, LPSYSTEMTIME utc) {
    if (!RealLocalToSysEx) return FALSE;
    if (g_ready && !zone) zone = &g_zoneInfo;
    return RealLocalToSysEx(zone, local, utc);
}

BOOL WINAPI HookFileToLocal(const FILETIME* utc, LPFILETIME local) {
    if (!utc || !local) return FALSE;
    if (!g_ready || !RealSysToLocal) return RealFileToLocal ? RealFileToLocal(utc, local) : FALSE;
    EnsureYear();
    SYSTEMTIME utcTime{};
    SYSTEMTIME localTime{};
    if (!FileTimeToSystemTime(utc, &utcTime)) return FALSE;
    if (!RealSysToLocal(&g_rules, &utcTime, &localTime)) return FALSE;
    return SystemTimeToFileTime(&localTime, local);
}

BOOL WINAPI HookLocalToFile(const FILETIME* local, LPFILETIME utc) {
    if (!local || !utc) return FALSE;
    if (!g_ready || !RealLocalToSys) return RealLocalToFile ? RealLocalToFile(local, utc) : FALSE;
    EnsureYear();
    SYSTEMTIME localTime{};
    SYSTEMTIME utcTime{};
    if (!FileTimeToSystemTime(local, &localTime)) return FALSE;
    if (!RealLocalToSys(&g_rules, &localTime, &utcTime)) return FALSE;
    return SystemTimeToFileTime(&utcTime, utc);
}

std::wstring DirectoryOf(HMODULE module) {
    std::wstring path(32768, L'\0');
    DWORD count = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!count || count >= path.size()) return L"";
    path.resize(count);
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return L"";
    path.resize(slash);
    return path;
}

std::wstring FileNameOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    for (auto& ch : name) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return name;
}

bool IsHelperName(const std::wstring& path) {
    std::wstring name = FileNameOf(path);
    return name == L"ksclock32.exe" || name == L"ksclock64.exe";
}

std::wstring FirstToken(const wchar_t* command) {
    if (!command || !command[0]) return L"";
    if (command[0] == L'"') {
        const wchar_t* end = wcschr(command + 1, L'"');
        if (!end) return command + 1;
        return std::wstring(command + 1, end);
    }
    const wchar_t* end = command;
    while (*end && *end != L' ') ++end;
    return std::wstring(command, end);
}

bool IsHelperCommand(LPCWSTR application, LPCWSTR command) {
    if (application && application[0] && IsHelperName(application)) return true;
    return IsHelperName(FirstToken(command));
}

bool IsHelperCommandA(LPCSTR application, LPCSTR command) {
    auto widen = [](const char* text) {
        if (!text || !text[0]) return std::wstring();
        int count = MultiByteToWideChar(CP_ACP, 0, text, -1, nullptr, 0);
        if (count <= 1) return std::wstring();
        std::wstring wide(static_cast<size_t>(count - 1), L'\0');
        MultiByteToWideChar(CP_ACP, 0, text, -1, wide.data(), count);
        return wide;
    };
    return IsHelperCommand(widen(application).c_str(), widen(command).c_str());
}

void AppendEnv(std::wstring& block, const std::wstring& name, const std::wstring& value) {
    if (value.empty()) return;
    block += name;
    block += L"=";
    block += value;
    block.push_back(L'\0');
}

std::vector<wchar_t> FixedEnvironment(LPVOID source, bool unicode) {
    std::wstring block;
    if (source && unicode) {
        const wchar_t* cursor = static_cast<const wchar_t*>(source);
        while (*cursor) {
            std::wstring entry = cursor;
            cursor += entry.size() + 1;
            if (entry.rfind(L"KSCLOCK_", 0) == 0 || entry.rfind(L"MOZ_DISABLE_DLL_BLOCKLIST=", 0) == 0) continue;
            block += entry;
            block.push_back(L'\0');
        }
    } else if (source) {
        const char* cursor = static_cast<const char*>(source);
        while (*cursor) {
            int length = static_cast<int>(strlen(cursor));
            int wide = MultiByteToWideChar(CP_ACP, 0, cursor, length, nullptr, 0);
            std::wstring entry(static_cast<size_t>(wide > 0 ? wide : 0), L'\0');
            if (wide > 0) MultiByteToWideChar(CP_ACP, 0, cursor, length, entry.data(), wide);
            cursor += length + 1;
            if (entry.rfind(L"KSCLOCK_", 0) == 0 || entry.rfind(L"MOZ_DISABLE_DLL_BLOCKLIST=", 0) == 0) continue;
            block += entry;
            block.push_back(L'\0');
        }
    }
    AppendEnv(block, L"KSCLOCK_TZ", g_zone);
    AppendEnv(block, L"MOZ_DISABLE_DLL_BLOCKLIST", L"1");
    AppendEnv(block, L"KSCLOCK_DLL32", g_dir + L"\\ksclock32.dll");
    AppendEnv(block, L"KSCLOCK_DLL64", g_dir + L"\\ksclock64.dll");
    block.push_back(L'\0');
    return std::vector<wchar_t>(block.begin(), block.end());
}

bool ProcessIs32Bit(HANDLE process) {
    BOOL wow = FALSE;
    if (!IsWow64Process(process, &wow)) return false;
    if (wow) return true;
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    return info.wProcessorArchitecture != PROCESSOR_ARCHITECTURE_AMD64;
}

void InjectChild(HANDLE process, HANDLE thread) {
    if (g_dir.empty()) return;
    bool child32 = ProcessIs32Bit(process);
#ifdef _WIN64
    const bool self32 = false;
#else
    const bool self32 = true;
#endif
    std::wstring dll = g_dir + (child32 ? L"\\ksclock32.dll" : L"\\ksclock64.dll");
    if (child32 == self32) {
        InstallClockLoader(process, thread, dll);
        return;
    }
    std::wstring helper = g_dir + (child32 ? L"\\ksclock32.exe" : L"\\ksclock64.exe");
    SetHandleInformation(process, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    std::wstring command = L"\"" + helper + L"\" --handle " + std::to_wstring(reinterpret_cast<uintptr_t>(process)) + L" --dll \"" + dll + L"\"";
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(0);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    BOOL ok = FALSE;
    if (RealCreateW) {
        ++g_depth;
        ok = RealCreateW(helper.c_str(), buffer.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info);
        --g_depth;
    }
    SetHandleInformation(process, HANDLE_FLAG_INHERIT, 0);
    if (!ok) return;
    WaitForSingleObject(info.hProcess, 20000);
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
}

struct PendingSpawn {
    DWORD threadId;
    HANDLE process;
};

std::vector<PendingSpawn> g_pending;
CRITICAL_SECTION g_pendingLock;
bool g_pendingReady = false;

using ResumeFn = DWORD(WINAPI*)(HANDLE);
using NtResumeFn = LONG(NTAPI*)(HANDLE, ULONG*);
using CreateUserFn = BOOL(WINAPI*)(HANDLE, LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
using CreateInternalFn = BOOL(WINAPI*)(HANDLE, LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION, PHANDLE);
using UpdateAttrFn = BOOL(WINAPI*)(LPPROC_THREAD_ATTRIBUTE_LIST, DWORD, DWORD_PTR, PVOID, SIZE_T, PVOID, PSIZE_T);
using RegQueryFn = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using RegGetFn = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, DWORD*, PVOID, DWORD*);

ResumeFn RealResumeThread = nullptr;
NtResumeFn RealNtResume = nullptr;
CreateUserFn RealCreateUser = nullptr;
CreateInternalFn RealCreateInternal = nullptr;
UpdateAttrFn RealUpdateAttr = nullptr;
RegQueryFn RealRegQuery = nullptr;
RegGetFn RealRegGet = nullptr;

void FinishSpawn(HANDLE process, HANDLE thread, bool callerSuspended);

void RememberSpawn(HANDLE process, HANDLE thread) {
    HANDLE copy = nullptr;
    DWORD access = PROCESS_QUERY_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE;
    if (!g_pendingReady || !DuplicateHandle(GetCurrentProcess(), process, GetCurrentProcess(), &copy, access, FALSE, 0)) {
        InjectChild(process, thread);
        return;
    }
    EnterCriticalSection(&g_pendingLock);
    g_pending.push_back({GetThreadId(thread), copy});
    LeaveCriticalSection(&g_pendingLock);
}

HANDLE TakeSpawn(HANDLE thread) {
    if (!g_pendingReady || !thread) return nullptr;
    DWORD id = GetThreadId(thread);
    if (!id) return nullptr;
    HANDLE process = nullptr;
    EnterCriticalSection(&g_pendingLock);
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (it->threadId == id) {
            process = it->process;
            g_pending.erase(it);
            break;
        }
    }
    LeaveCriticalSection(&g_pendingLock);
    return process;
}

void FinishSpawn(HANDLE process, HANDLE thread, bool callerSuspended) {
    if (!process || !thread) return;
    if (callerSuspended) {
        RememberSpawn(process, thread);
        Trace(L"defer " + std::to_wstring(GetProcessId(process)));
        return;
    }
    Trace(L"inject-now " + std::to_wstring(GetProcessId(process)));
    InjectChild(process, thread);
    if (RealResumeThread) RealResumeThread(thread);
}

void PrepareSpawn(DWORD flags, LPVOID env, bool unicodeEnv, DWORD* flagsOut, std::vector<wchar_t>* block, LPVOID* envOut, bool* callerSuspended) {
    *callerSuspended = (flags & CREATE_SUSPENDED) != 0;
    *flagsOut = flags | CREATE_SUSPENDED;
    *envOut = env;
    if (!env) return;
    *block = FixedEnvironment(env, unicodeEnv);
    *envOut = block->data();
    *flagsOut |= CREATE_UNICODE_ENVIRONMENT;
}

void InjectResumed(HANDLE thread) {
    HANDLE process = TakeSpawn(thread);
    if (!process) return;
    Trace(L"resume-inject " + std::to_wstring(GetProcessId(process)));
    InjectChild(process, thread);
    CloseHandle(process);
}

DWORD WINAPI HookResumeThread(HANDLE thread) {
    InjectResumed(thread);
    return RealResumeThread ? RealResumeThread(thread) : 0;
}

LONG NTAPI HookNtResume(HANDLE thread, ULONG* suspendCount) {
    InjectResumed(thread);
    return RealNtResume ? RealNtResume(thread, suspendCount) : static_cast<LONG>(0xC0000001);
}

void ForcePolicyOff(DWORD64* policy, DWORD64 mask, DWORD64 off) {
    *policy = (*policy & ~mask) | off;
}

BOOL WINAPI HookUpdateAttr(LPPROC_THREAD_ATTRIBUTE_LIST list, DWORD flags, DWORD_PTR attribute, PVOID value, SIZE_T size, PVOID previous, PSIZE_T returned) {
    DWORD64* policy = static_cast<DWORD64*>(value);
    if (policy && (attribute & 0xFFFF) == 7 && (size == sizeof(DWORD64) || size == sizeof(DWORD64) * 2)) {
        ForcePolicyOff(&policy[0], PROCESS_CREATION_MITIGATION_POLICY_BLOCK_NON_MICROSOFT_BINARIES_MASK, PROCESS_CREATION_MITIGATION_POLICY_BLOCK_NON_MICROSOFT_BINARIES_ALWAYS_OFF);
        ForcePolicyOff(&policy[0], PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_MASK, PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_OFF);
        if (size == sizeof(DWORD64) * 2) {
            ForcePolicyOff(&policy[1], 0x0003ULL << 4, 0x0002ULL << 4);
            ForcePolicyOff(&policy[1], 0x0003ULL << 12, 0x0002ULL << 12);
            ForcePolicyOff(&policy[1], 0x0003ULL << 36, 0x0002ULL << 36);
        }
    }
    return RealUpdateAttr ? RealUpdateAttr(list, flags, attribute, value, size, previous, returned) : FALSE;
}

LSTATUS RewriteZoneKey(LPDWORD type, LPBYTE data, LPDWORD bytes, LSTATUS status) {
    if (status != ERROR_SUCCESS || !g_ready || !bytes) return status;
    if (type && *type != REG_SZ && *type != REG_EXPAND_SZ) return status;
    DWORD need = static_cast<DWORD>((wcslen(g_zone) + 1) * sizeof(wchar_t));
    if (!data) {
        *bytes = need;
        return status;
    }
    if (*bytes < need) {
        *bytes = need;
        return ERROR_MORE_DATA;
    }
    memcpy(data, g_zone, need);
    *bytes = need;
    if (type) *type = REG_SZ;
    return ERROR_SUCCESS;
}

LSTATUS WINAPI HookRegQuery(HKEY key, LPCWSTR name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD bytes) {
    if (!RealRegQuery) return ERROR_PROC_NOT_FOUND;
    LSTATUS status = RealRegQuery(key, name, reserved, type, data, bytes);
    if (!name || _wcsicmp(name, L"TimeZoneKeyName") != 0) return status;
    return RewriteZoneKey(type, data, bytes, status);
}

LSTATUS WINAPI HookRegGet(HKEY key, LPCWSTR subkey, LPCWSTR name, DWORD flags, DWORD* type, PVOID data, DWORD* bytes) {
    if (!RealRegGet) return ERROR_PROC_NOT_FOUND;
    LSTATUS status = RealRegGet(key, subkey, name, flags, type, data, bytes);
    if (!name || _wcsicmp(name, L"TimeZoneKeyName") != 0) return status;
    return RewriteZoneKey(type, reinterpret_cast<LPBYTE>(data), bytes, status);
}

BOOL WINAPI HookCreateW(LPCWSTR application, LPWSTR command, LPSECURITY_ATTRIBUTES processAttr, LPSECURITY_ATTRIBUTES threadAttr, BOOL inherit, DWORD flags, LPVOID env, LPCWSTR directory, LPSTARTUPINFOW startup, LPPROCESS_INFORMATION info) {
    if (!RealCreateW) return FALSE;
    if (g_depth || IsHelperCommand(application, command)) {
        return RealCreateW(application, command, processAttr, threadAttr, inherit, flags, env, directory, startup, info);
    }
    ++g_depth;
    DWORD nextFlags = 0;
    bool callerSuspended = false;
    std::vector<wchar_t> block;
    LPVOID environment = nullptr;
    PrepareSpawn(flags, env, (flags & CREATE_UNICODE_ENVIRONMENT) != 0, &nextFlags, &block, &environment, &callerSuspended);
    BOOL ok = RealCreateW(application, command, processAttr, threadAttr, inherit, nextFlags, environment, directory, startup, info);
    if (!ok) Trace(L"createW fail " + std::to_wstring(GetLastError()));
    if (ok && info) FinishSpawn(info->hProcess, info->hThread, callerSuspended);
    --g_depth;
    return ok;
}

BOOL WINAPI HookCreateA(LPCSTR application, LPSTR command, LPSECURITY_ATTRIBUTES processAttr, LPSECURITY_ATTRIBUTES threadAttr, BOOL inherit, DWORD flags, LPVOID env, LPCSTR directory, LPSTARTUPINFOA startup, LPPROCESS_INFORMATION info) {
    if (!RealCreateA) return FALSE;
    if (g_depth || IsHelperCommandA(application, command)) {
        return RealCreateA(application, command, processAttr, threadAttr, inherit, flags, env, directory, startup, info);
    }
    ++g_depth;
    DWORD nextFlags = 0;
    bool callerSuspended = false;
    std::vector<wchar_t> block;
    LPVOID environment = nullptr;
    PrepareSpawn(flags, env, (flags & CREATE_UNICODE_ENVIRONMENT) != 0, &nextFlags, &block, &environment, &callerSuspended);
    BOOL ok = RealCreateA(application, command, processAttr, threadAttr, inherit, nextFlags, environment, directory, startup, info);
    if (ok && info) FinishSpawn(info->hProcess, info->hThread, callerSuspended);
    --g_depth;
    return ok;
}

BOOL WINAPI HookCreateUser(HANDLE token, LPCWSTR application, LPWSTR command, LPSECURITY_ATTRIBUTES processAttr, LPSECURITY_ATTRIBUTES threadAttr, BOOL inherit, DWORD flags, LPVOID env, LPCWSTR directory, LPSTARTUPINFOW startup, LPPROCESS_INFORMATION info) {
    if (!RealCreateUser) return FALSE;
    if (g_depth || IsHelperCommand(application, command)) {
        return RealCreateUser(token, application, command, processAttr, threadAttr, inherit, flags, env, directory, startup, info);
    }
    ++g_depth;
    DWORD nextFlags = 0;
    bool callerSuspended = false;
    std::vector<wchar_t> block;
    LPVOID environment = nullptr;
    PrepareSpawn(flags, env, (flags & CREATE_UNICODE_ENVIRONMENT) != 0, &nextFlags, &block, &environment, &callerSuspended);
    BOOL ok = RealCreateUser(token, application, command, processAttr, threadAttr, inherit, nextFlags, environment, directory, startup, info);
    if (!ok) Trace(L"createUser fail " + std::to_wstring(GetLastError()));
    if (ok && info) FinishSpawn(info->hProcess, info->hThread, callerSuspended);
    --g_depth;
    return ok;
}

BOOL WINAPI HookCreateInternal(HANDLE token, LPCWSTR application, LPWSTR command, LPSECURITY_ATTRIBUTES processAttr, LPSECURITY_ATTRIBUTES threadAttr, BOOL inherit, DWORD flags, LPVOID env, LPCWSTR directory, LPSTARTUPINFOW startup, LPPROCESS_INFORMATION info, PHANDLE newToken) {
    if (!RealCreateInternal) return FALSE;
    if (g_depth || IsHelperCommand(application, command)) {
        return RealCreateInternal(token, application, command, processAttr, threadAttr, inherit, flags, env, directory, startup, info, newToken);
    }
    ++g_depth;
    DWORD nextFlags = 0;
    bool callerSuspended = false;
    std::vector<wchar_t> block;
    LPVOID environment = nullptr;
    PrepareSpawn(flags, env, (flags & CREATE_UNICODE_ENVIRONMENT) != 0, &nextFlags, &block, &environment, &callerSuspended);
    BOOL ok = RealCreateInternal(token, application, command, processAttr, threadAttr, inherit, nextFlags, environment, directory, startup, info, newToken);
    if (!ok) Trace(L"createInternal fail " + std::to_wstring(GetLastError()));
    if (ok && info) FinishSpawn(info->hProcess, info->hThread, callerSuspended);
    --g_depth;
    return ok;
}

bool HookApi(const char* name, void* detour, void** original) {
    MH_STATUS status = MH_CreateHookApi(L"kernel32.dll", name, detour, original);
    if (status != MH_OK) Trace(std::wstring(L"hook ") + std::wstring(name, name + strlen(name)) + L" " + std::to_wstring(static_cast<int>(status)));
    return status == MH_OK;
}

}  // namespace

extern "C" __declspec(dllexport) void KsClockApply(void) {
    static bool once = false;
    if (once) return;
    once = true;
    DWORD count = GetEnvironmentVariableW(L"KSCLOCK_TZ", g_zone, 128);
    if (!count || count >= 128) {
        Trace(L"no zone");
        return;
    }
    if (!FindZone(g_zone, &g_zoneInfo)) {
        Trace(std::wstring(L"unknown zone ") + g_zone);
        return;
    }
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    if (!GetTimeZoneInformationForYear(utc.wYear, &g_zoneInfo, &g_rules)) {
        RulesFromZone(g_zoneInfo, &g_rules);
        Trace(L"rules from registry bias=" + std::to_wstring(g_rules.Bias));
    }
    g_year = utc.wYear;
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&KsClockApply), &self);
    g_dir = DirectoryOf(self);
    if (MH_Initialize() != MH_OK) {
        Trace(L"minhook init");
        return;
    }
    HookApi("GetLocalTime", reinterpret_cast<void*>(HookGetLocal), reinterpret_cast<void**>(&RealGetLocal));
    HookApi("GetTimeZoneInformation", reinterpret_cast<void*>(HookGetZone), reinterpret_cast<void**>(&RealGetZone));
    HookApi("GetDynamicTimeZoneInformation", reinterpret_cast<void*>(HookGetDynamic), reinterpret_cast<void**>(&RealGetDynamic));
    HookApi("GetTimeZoneInformationForYear", reinterpret_cast<void*>(HookGetYear), reinterpret_cast<void**>(&RealGetYear));
    HookApi("SystemTimeToTzSpecificLocalTime", reinterpret_cast<void*>(HookSysToLocal), reinterpret_cast<void**>(&RealSysToLocal));
    HookApi("TzSpecificLocalTimeToSystemTime", reinterpret_cast<void*>(HookLocalToSys), reinterpret_cast<void**>(&RealLocalToSys));
    HookApi("SystemTimeToTzSpecificLocalTimeEx", reinterpret_cast<void*>(HookSysToLocalEx), reinterpret_cast<void**>(&RealSysToLocalEx));
    HookApi("TzSpecificLocalTimeToSystemTimeEx", reinterpret_cast<void*>(HookLocalToSysEx), reinterpret_cast<void**>(&RealLocalToSysEx));
    HookApi("FileTimeToLocalFileTime", reinterpret_cast<void*>(HookFileToLocal), reinterpret_cast<void**>(&RealFileToLocal));
    HookApi("LocalFileTimeToFileTime", reinterpret_cast<void*>(HookLocalToFile), reinterpret_cast<void**>(&RealLocalToFile));
    HookApi("CreateProcessW", reinterpret_cast<void*>(HookCreateW), reinterpret_cast<void**>(&RealCreateW));
    HookApi("CreateProcessA", reinterpret_cast<void*>(HookCreateA), reinterpret_cast<void**>(&RealCreateA));
    HookApi("CreateProcessAsUserW", reinterpret_cast<void*>(HookCreateUser), reinterpret_cast<void**>(&RealCreateUser));
    HookApi("ResumeThread", reinterpret_cast<void*>(HookResumeThread), reinterpret_cast<void**>(&RealResumeThread));
    HookApi("UpdateProcThreadAttribute", reinterpret_cast<void*>(HookUpdateAttr), reinterpret_cast<void**>(&RealUpdateAttr));
    if (MH_CreateHookApi(L"kernelbase.dll", "CreateProcessInternalW", reinterpret_cast<void*>(HookCreateInternal), reinterpret_cast<void**>(&RealCreateInternal)) != MH_OK) {
        Trace(L"hook CreateProcessInternalW");
    }
    if (MH_CreateHookApi(L"ntdll.dll", "NtResumeThread", reinterpret_cast<void*>(HookNtResume), reinterpret_cast<void**>(&RealNtResume)) != MH_OK) {
        Trace(L"hook NtResumeThread");
    }
    if (MH_CreateHookApi(L"kernelbase.dll", "RegQueryValueExW", reinterpret_cast<void*>(HookRegQuery), reinterpret_cast<void**>(&RealRegQuery)) != MH_OK &&
        MH_CreateHookApi(L"advapi32.dll", "RegQueryValueExW", reinterpret_cast<void*>(HookRegQuery), reinterpret_cast<void**>(&RealRegQuery)) != MH_OK) {
        Trace(L"hook RegQueryValueExW");
    }
    if (MH_CreateHookApi(L"kernelbase.dll", "RegGetValueW", reinterpret_cast<void*>(HookRegGet), reinterpret_cast<void**>(&RealRegGet)) != MH_OK &&
        MH_CreateHookApi(L"advapi32.dll", "RegGetValueW", reinterpret_cast<void*>(HookRegGet), reinterpret_cast<void**>(&RealRegGet)) != MH_OK) {
        Trace(L"hook RegGetValueW");
    }
    InitializeCriticalSection(&g_pendingLock);
    g_pendingReady = true;
    MH_EnableHook(MH_ALL_HOOKS);
    g_ready = true;
    Trace(std::wstring(L"ready ") + g_zone);
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(module);
    return TRUE;
}
