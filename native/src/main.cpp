#include "ks.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

static void EnableDpi() {
    auto set = reinterpret_cast<BOOL (WINAPI*)(HANDLE)>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (set) set(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));
    else SetProcessDPIAware();
}

static std::wstring LowerArg(std::wstring text) {
    for (auto& ch : text) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return text;
}

static void Warn(const std::wstring& text) {
    UINT flags = MB_OK | MB_ICONWARNING;
    if (Persian()) flags |= MB_RTLREADING | MB_RIGHT;
    MessageBoxW(nullptr, text.c_str(), T(L"appTitle").c_str(), flags);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    g_inst = instance;
    EnableDpi();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool background = false;
    bool removeAll = false;
    bool selfTest = false;
    bool clockTest = false;
    for (int i = 1; argv && i < argc; ++i) {
        std::wstring arg = LowerArg(argv[i]);
        if (arg == L"--background" || arg == L"-background" || arg == L"/background") background = true;
        else if (arg == L"--remove-all" || arg == L"--removeall" || arg == L"-remove-all" || arg == L"-removeall") removeAll = true;
        else if (arg == L"--self-test" || arg == L"--selftest" || arg == L"-selftest") selfTest = true;
        else if (arg == L"--clock-self-test" || arg == L"--clockselftest") clockTest = true;
        else if (arg == L"--clock-launch" && i + 2 < argc) {
            if (AttachConsole(ATTACH_PARENT_PROCESS)) {
                FILE* console = nullptr;
                freopen_s(&console, "CONOUT$", "w", stdout);
            }
            InitPaths();
            g_config = DefaultConfig();
            g_config.language = L"en";
            std::wstring extra;
            for (int n = i + 3; n < argc; ++n) {
                if (!extra.empty()) extra += L" ";
                if (wcschr(argv[n], L' ')) extra += L"\"" + std::wstring(argv[n]) + L"\"";
                else extra += argv[n];
            }
            std::wstring error = LaunchWithZone(argv[i + 1], argv[i + 2], nullptr, nullptr, extra.empty() ? nullptr : extra.c_str());
            if (!error.empty()) {
                printf("%ls\n", error.c_str());
                LocalFree(argv);
                return 1;
            }
            LocalFree(argv);
            return 0;
        }
    }
    if (argv) LocalFree(argv);

    if (selfTest) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* console = nullptr;
            freopen_s(&console, "CONOUT$", "w", stdout);
        }
        HRESULT ole = OleInitialize(nullptr);
        InitPaths();
        g_config = DefaultConfig();
        int code = RunSelfTest();
        ShutdownWinsock();
        if (SUCCEEDED(ole)) OleUninitialize();
        return code;
    }

    if (clockTest) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* console = nullptr;
            freopen_s(&console, "CONOUT$", "w", stdout);
        }
        InitPaths();
        g_config = DefaultConfig();
        g_config.language = L"en";
        int code = RunClockSelfTest();
        return code;
    }

    HRESULT ole = OleInitialize(nullptr);
    if (FAILED(ole)) return 1;
    InitPaths();
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);

    if (removeAll) {
        try { g_config = ReadConfig(); }
        catch (...) { g_config = DefaultConfig(); }
        if (!IsAdmin()) {
            if (!RelaunchElevated(background, true)) {
                Warn(T(L"emergencyAdmin"));
                OleUninitialize();
                return 1;
            }
            OleUninitialize();
            return 0;
        }
        RunEmergency();
        OleUninitialize();
        return 0;
    }

    try {
        g_config = ReadConfig();
        TouchStamp();
    } catch (const KsError& error) {
        Log(error.message);
        g_config = DefaultConfig();
    }

    if (!IsAdmin() && (g_config.enabled || g_config.domainsEnabled)) {
        if (!RelaunchElevated(background, false)) {
            Warn(g_config.enabled ? T(L"protectionNeedsAdmin") : T(L"domainNeedsAdmin"));
            OleUninitialize();
            return 1;
        }
        OleUninitialize();
        return 0;
    }

    if (!AcquireAppMutex()) {
        Warn(T(L"alreadyOpen"));
        OleUninitialize();
        return 0;
    }
    if (g_config.startWithWindows && IsAdmin()) {
        try { RegisterStartup(); }
        catch (const KsError& error) { Log(error.message); }
    }
    try { CreateDesktopShortcut(true); }
    catch (const KsError& error) { Log(error.message); }

    RunUi(background);
    ShutdownWinsock();
    ReleaseAppMutex();
    OleUninitialize();
    return 0;
}
