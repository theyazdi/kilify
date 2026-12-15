#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

static void WriteOut(const std::string& text) {
    DWORD wrote = 0;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!text.empty()) WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr);
}

static void Report(const char* prefix) {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    SYSTEMTIME local{};
    GetLocalTime(&local);
    FILETIME fileUtc{};
    FILETIME fileLocal{};
    SystemTimeToFileTime(&utc, &fileUtc);
    SystemTimeToFileTime(&local, &fileLocal);
    ULARGE_INTEGER rawUtc{};
    ULARGE_INTEGER rawLocal{};
    rawUtc.LowPart = fileUtc.dwLowDateTime;
    rawUtc.HighPart = fileUtc.dwHighDateTime;
    rawLocal.LowPart = fileLocal.dwLowDateTime;
    rawLocal.HighPart = fileLocal.dwHighDateTime;
    long long seconds = static_cast<long long>(rawLocal.QuadPart - rawUtc.QuadPart) / 10000000LL;
    long long minutes = (seconds + (seconds >= 0 ? 30 : -30)) / 60;
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    GetDynamicTimeZoneInformation(&zone);
    char key[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, zone.TimeZoneKeyName, -1, key, sizeof(key), nullptr, nullptr);
    char line[512];
    sprintf_s(line, "%skey=%s\n%sdelta=%lld\n%sutc=%llu\n%sbits=%d\n",
        prefix, key, prefix, minutes, prefix, static_cast<unsigned long long>(rawUtc.QuadPart), prefix, static_cast<int>(sizeof(void*)) * 8);
    WriteOut(line);
}

static std::string ReadAll(HANDLE pipe) {
    std::string text;
    char buffer[512];
    DWORD got = 0;
    while (ReadFile(pipe, buffer, sizeof(buffer), &got, nullptr) && got) text.append(buffer, got);
    return text;
}

int wmain(int argc, wchar_t** argv) {
    bool spawn = argc > 1 && wcscmp(argv[1], L"--spawn") == 0;
    Report("");
    if (!spawn) return 0;
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768) {
        WriteOut("childerror=path\n");
        return 0;
    }
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    if (!CreatePipe(&read, &write, &security, 0)) {
        WriteOut("childerror=pipe\n");
        return 0;
    }
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = write;
    startup.hStdError = write;
    std::wstring command = L"\"" + std::wstring(path) + L"\"";
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(0);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path, buffer.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
        WriteOut("childerror=create\n");
        CloseHandle(write);
        CloseHandle(read);
        return 0;
    }
    CloseHandle(write);
    WaitForSingleObject(process.hProcess, 15000);
    std::string child = ReadAll(read);
    CloseHandle(read);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    std::string prefixed;
    std::string line;
    for (char ch : child) {
        if (ch == '\n') {
            prefixed += "child";
            prefixed += line;
            prefixed += "\n";
            line.clear();
        } else if (ch != '\r') {
            line.push_back(ch);
        }
    }
    if (!line.empty()) {
        prefixed += "child";
        prefixed += line;
        prefixed += "\n";
    }
    WriteOut(prefixed);
    return 0;
}
