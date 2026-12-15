#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <string>
#include <vector>
#include <cstdint>
#include <stdexcept>

struct KsError : std::runtime_error {
    std::wstring message;
    explicit KsError(std::wstring text);
};

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ComPtr() = default;
    ~ComPtr() { Reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    void Reset() {
        if (p) {
            p->Release();
            p = nullptr;
        }
    }
    T* Get() const { return p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
    T** Put() {
        Reset();
        return &p;
    }
};

struct Adapter {
    std::wstring name;
    std::wstring description;
    bool upWithIp = false;
    bool present = true;
};

struct AppEntry {
    std::wstring id;
    std::wstring name;
    std::wstring path;
    std::wstring adapter;
    std::wstring ruleName;
};

struct DomainEntry {
    std::wstring id;
    std::wstring name;
    std::wstring adapter;
    bool enabled = true;
    std::wstring ruleName;
};

struct DomainBlock {
    std::wstring id;
    std::wstring name;
    std::wstring adapter;
    bool ready = false;
    std::vector<std::wstring> addresses;
    std::vector<std::wstring> blocked;
    std::vector<std::wstring> allowed;
};

struct Traffic {
    bool ready = false;
    std::vector<std::wstring> allowed;
    std::vector<std::wstring> blocked;
};

struct PlanEntry {
    std::wstring id;
    std::wstring name;
    std::wstring path;
    std::wstring adapter;
    bool ready = false;
    std::vector<std::wstring> allowed;
    std::vector<std::wstring> blocked;
};

struct Plan {
    std::vector<Adapter> adapters;
    std::vector<PlanEntry> apps;
    bool allReady = false;
    bool anyClosed = false;
};

struct ClockEntry {
    std::wstring id;
    std::wstring name;
    std::wstring path;
    std::wstring zone;
};

struct ZoneChoice {
    std::wstring key;
    std::wstring display;
};

struct Config {
    bool enabled = false;
    bool allowLan = true;
    bool startWithWindows = false;
    bool domainsEnabled = false;
    std::wstring language = L"fa";
    std::vector<AppEntry> apps;
    std::vector<DomainEntry> domains;
    std::vector<ClockEntry> clocks;
};

constexpr UINT WM_APP_DOMAIN = WM_APP + 4;

struct Paths {
    std::wstring root;
    std::wstring config;
    std::wstring log;
    std::wstring armed;
};

struct PickedApp {
    std::wstring name;
    std::wstring path;
    bool fromFile = false;
    std::wstring adapter;
};

extern Paths g_paths;
extern Config g_config;
extern Plan g_plan;
extern std::wstring g_lastError;
extern std::wstring g_lastSignature;
extern ULONGLONG g_nextSync;
extern HINSTANCE g_inst;

std::wstring T(const wchar_t* key);
bool Persian();
std::wstring Format(std::wstring pattern, const std::wstring& a, const std::wstring& b = L"");
std::wstring Join(const std::vector<std::wstring>& parts, const wchar_t* sep);
std::wstring Lower(std::wstring value);
std::wstring FullPath(const std::wstring& path);
std::wstring NormalizePath(const std::wstring& path);
bool IeEquals(const std::wstring& a, const std::wstring& b);
bool FileExists(const std::wstring& path);
std::wstring FileNameOf(const std::wstring& path);
std::wstring FileNameNoExt(const std::wstring& path);
std::wstring ExePath();
std::wstring ExeDir();
std::wstring NewId();
std::wstring HResultText(HRESULT hr);
std::wstring WideFromUtf8(const std::string& bytes);
std::string Utf8FromWide(const std::wstring& text);

void Log(const std::wstring& message);
void NoteWork(const std::wstring& text);
void KeepUiAlive();
void InitPaths();
void SetPaths(const std::wstring& root);
Config DefaultConfig();
Config ReadConfig();
void SaveConfig(const Config& config);
void SaveConfig();
void TouchStamp();
bool ImportConfigIfChanged();
bool DiskSaysDisabled();
bool DiskSaysDomainsOff();
void ForceRootOff(const std::wstring& root);

std::wstring NormalizeDomain(const std::wstring& text);
bool DomainCovers(const std::wstring& queryName, const std::wstring& ruleName);
std::wstring DomainStateKey(const std::vector<Adapter>& rows);
std::vector<DomainBlock> CollectDomainBlocks(const std::vector<Adapter>& rows);
std::wstring DomainSummary(const std::vector<Adapter>& rows);
bool DomainAttention(const std::vector<Adapter>& rows);
bool DomainDnsListening();
void PublishDomainWatch();
void MarkDomainSync();
void NoteDomainApplied();
void SetDomainSyncWindow(HWND hwnd);
void SetWorkerSync(bool on);
bool WorkerSyncing();
void LoadDomainCache();
void ShutdownWinsock();
void StartDomainMonitor();
void SignalStopDomainMonitor();
void JoinDomainMonitor();
void ShutdownDomainMonitor();
void RequestDomainSync();
bool SyncInProgress();
void NoteSyncRetry();
void ApplyDomainNames(const std::vector<std::wstring>& names);
void ApplyDomainRoutes(const std::vector<DomainBlock>& blocks);
void ClearDomainNetwork();

std::wstring DeniedReason(const std::wstring& path);
Traffic TrafficFor(const std::vector<Adapter>& rows, const std::wstring& adapterName);
Plan BuildPlan(const std::vector<Adapter>& rows);
std::wstring AppSignature(const Plan& plan);
std::wstring RuleSignature(const Plan& plan);
std::wstring ReadyKey(const Plan& plan);
bool RuleIsSafe(const std::vector<std::wstring>& applied, const std::vector<std::wstring>& allowed);
bool SameProgram(const std::wstring& actual, const std::wstring& expected);
int RunSelfTest();

std::vector<Adapter> LiveAdapters();

bool IsAdmin();
void RegisterStartup();
void UnregisterStartup();
bool RelaunchElevated(bool background, bool removeAll);
bool AcquireAppMutex();
void ReleaseAppMutex();

struct FirewallReport {
    bool skipped = false;
    ULONGLONG milliseconds = 0;
    std::wstring error;
};
int ClearFirewall();
void RemoveRuleByName(const std::wstring& name);
void SyncRules(const Plan* plan);
FirewallReport FirewallSelfCheck();

std::wstring FriendlyName(const std::wstring& path, const std::wstring& fallback);
std::wstring ResolveUserPath(const std::wstring& path);
std::vector<PickedApp> RunningApps();
std::vector<PickedApp> StartMenuApps();
void CreateDesktopShortcut(bool quiet);
HICON MakeShieldIcon(COLORREF color);

void RunUi(bool startInTray);
void RunEmergency();

std::vector<ZoneChoice> TimeZones();
std::wstring ZoneLabel(const std::wstring& key);
bool ZoneLocalTime(const std::wstring& key, SYSTEMTIME* local);
std::wstring ClockBlockReason(const std::wstring& path);
bool ClockAlreadyRunning(const std::wstring& path);
std::wstring LaunchWithZone(const std::wstring& path, const std::wstring& zone, HANDLE stdOut = nullptr, HANDLE* processOut = nullptr, const wchar_t* arguments = nullptr);
int RunClockSelfTest();
