#include "inject.h"

#include <shellapi.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    uintptr_t handleValue = 0;
    unsigned long pid = 0;
    std::wstring dll;
    for (int i = 1; argv && i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--handle" && i + 1 < argc) handleValue = static_cast<uintptr_t>(wcstoull(argv[++i], nullptr, 10));
        else if (arg == L"--pid" && i + 1 < argc) pid = wcstoul(argv[++i], nullptr, 10);
        else if (arg == L"--dll" && i + 1 < argc) dll = argv[++i];
    }
    if (argv) LocalFree(argv);
    if (dll.empty()) return static_cast<int>(InjectCode::Api);
    HANDLE process = nullptr;
    if (handleValue) process = reinterpret_cast<HANDLE>(handleValue);
    else {
        process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION, FALSE, pid);
    }
    if (!process) return static_cast<int>(InjectCode::Api);
    InjectCode code = InstallClockLoader(process, nullptr, dll);
    CloseHandle(process);
    return static_cast<int>(code);
}
