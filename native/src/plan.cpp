#include "ks.h"

#include <algorithm>
#include <cstdio>
#include <set>

std::wstring DeniedReason(const std::wstring& path) {
    if (path.empty()) return T(L"denyEmpty");
    std::wstring name = Lower(FileNameOf(path));
    static const wchar_t* denied[] = {
        L"svchost.exe", L"lsass.exe", L"csrss.exe", L"wininit.exe", L"services.exe", L"smss.exe",
        L"winlogon.exe", L"dwm.exe", L"sihost.exe", L"fontdrvhost.exe", L"lsaiso.exe",
        L"securityhealthservice.exe", L"msmpeng.exe", L"powershell.exe", L"pwsh.exe",
        L"openvpn.exe", L"openvpn-gui.exe", L"openvpnserv.exe", L"openvpnserv2.exe",
        L"openvpnconnect.exe", L"ovpnhelper_service.exe", L"agent_ovpnconnect.exe",
        L"ovpntray.exe", L"ovpnagent.exe", L"msiexec.exe", L"cmd.exe", L"rundll32.exe",
        L"conhost.exe", L"dllhost.exe", L"taskhostw.exe", L"explorer.exe"
    };
    for (const wchar_t* item : denied) {
        if (name == item) return Format(T(L"denySystem"), name);
    }
    std::wstring full = Lower(path);
    if (full.find(L"\\windows\\system32\\") != std::wstring::npos ||
        full.find(L"\\windows\\syswow64\\") != std::wstring::npos ||
        full.find(L"\\windows\\winsxs\\") != std::wstring::npos) {
        return T(L"denyWindows");
    }
    return L"";
}

Traffic TrafficFor(const std::vector<Adapter>& rows, const std::wstring& adapterName) {
    std::vector<std::wstring> order;
    bool ready = false;
    for (const Adapter& row : rows) {
        if (row.name.empty()) continue;
        bool seen = false;
        for (const auto& name : order) {
            if (IeEquals(name, row.name)) { seen = true; break; }
        }
        if (seen) continue;
        order.push_back(row.name);
        if (!adapterName.empty() && IeEquals(row.name, adapterName) && row.upWithIp) ready = true;
    }
    Traffic traffic;
    traffic.ready = ready;
    for (const std::wstring& name : order) {
        const Adapter* row = nullptr;
        for (const Adapter& item : rows) {
            if (IeEquals(item.name, name)) { row = &item; break; }
        }
        if (!row || !row->present) continue;
        if (ready && IeEquals(name, adapterName)) traffic.allowed.push_back(name);
        else traffic.blocked.push_back(name);
    }
    return traffic;
}

Plan BuildPlan(const std::vector<Adapter>& rows) {
    Plan plan;
    plan.adapters = rows;
    int closed = 0;
    for (const AppEntry& app : g_config.apps) {
        if (app.path.empty()) continue;
        Traffic traffic = TrafficFor(rows, app.adapter);
        if (!traffic.ready) ++closed;
        PlanEntry entry;
        entry.id = app.id;
        entry.name = app.name;
        entry.path = app.path;
        entry.adapter = app.adapter;
        entry.ready = traffic.ready;
        entry.allowed = std::move(traffic.allowed);
        entry.blocked = std::move(traffic.blocked);
        plan.apps.push_back(std::move(entry));
    }
    plan.allReady = !plan.apps.empty() && closed == 0;
    plan.anyClosed = closed > 0;
    return plan;
}

std::wstring AppSignature(const Plan& plan) {
    if (!g_config.enabled) return L"off";
    std::wstring remote = g_config.allowLan ? L"Internet" : L"Any";
    std::vector<std::wstring> parts;
    for (const PlanEntry& entry : plan.apps) {
        if (entry.path.empty()) continue;
        std::vector<std::wstring> blocked;
        for (const auto& name : entry.blocked) {
            if (!name.empty()) blocked.push_back(Lower(name));
        }
        std::sort(blocked.begin(), blocked.end());
        blocked.erase(std::unique(blocked.begin(), blocked.end()), blocked.end());
        parts.push_back(Lower(entry.path) + L"|" + Lower(entry.adapter) + L"|" + Join(blocked, L","));
    }
    std::sort(parts.begin(), parts.end());
    return L"on|" + remote + L"|" + Join(parts, L";");
}

std::wstring RuleSignature(const Plan& plan) {
    if (!g_config.enabled && !g_config.domainsEnabled) return L"off";
    std::wstring sig = g_config.enabled ? AppSignature(plan) : L"off";
    if (!g_config.domainsEnabled) return sig;
    return sig + L"\n" + DomainStateKey(plan.adapters);
}

std::wstring ReadyKey(const Plan& plan) {
    std::vector<std::wstring> parts;
    for (const PlanEntry& entry : plan.apps) {
        parts.push_back(entry.id + L"=" + (entry.ready ? L"1" : L"0") + L"|" + entry.adapter);
    }
    std::sort(parts.begin(), parts.end());
    return Join(parts, L";");
}

bool RuleIsSafe(const std::vector<std::wstring>& applied, const std::vector<std::wstring>& allowed) {
    std::vector<std::wstring> items;
    for (const auto& item : applied) {
        if (item.empty() || IeEquals(item, L"Any") || IeEquals(item, L"All")) continue;
        items.push_back(item);
    }
    if (items.empty()) return false;
    for (const auto& item : items) {
        for (const auto& allow : allowed) {
            if (IeEquals(item, allow)) return false;
        }
    }
    return true;
}

bool SameProgram(const std::wstring& actual, const std::wstring& expected) {
    if (actual.empty() || IeEquals(actual, L"Any") || actual == L"*") return false;
    return IeEquals(NormalizePath(actual), NormalizePath(expected));
}

namespace {

void Out(FILE* file, const char* line) {
    printf("%s\n", line);
    fflush(stdout);
    if (file) {
        fputs(line, file);
        fputc('\n', file);
        fflush(file);
    }
}

std::wstring TempRoot() {
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    return std::wstring(temp) + L"KillSwitchTest-" + NewId();
}

}  // namespace

int RunSelfTest() {
    FILE* file = nullptr;
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    std::wstring report = std::wstring(temp) + L"KillSwitch-selftest.txt";
    _wfopen_s(&file, report.c_str(), L"w");
    int failed = 0;
    auto check = [&](const char* name, bool ok) {
        char line[256];
        sprintf_s(line, "%s  %s", ok ? "PASS" : "FAIL", name);
        Out(file, line);
        if (!ok) ++failed;
    };
    Paths saved = g_paths;
    Config savedConfig = g_config;
    try {
        Adapter wifi{L"Wi-Fi", L"", true, true};
        Adapter down{L"Ethernet 2", L"", false, true};
        Traffic closed = TrafficFor({wifi, down}, L"Ethernet 2");
        check("adapter down blocks both", !closed.ready && closed.blocked.size() == 2);

        Adapter up{L"Ethernet 2", L"", true, true};
        Traffic open = TrafficFor({wifi, up}, L"Ethernet 2");
        bool openAllowed = false, openBlocked = false, openKeeps = true;
        for (const auto& name : open.allowed) if (IeEquals(name, L"Ethernet 2")) openAllowed = true;
        for (const auto& name : open.blocked) {
            if (IeEquals(name, L"Wi-Fi")) openBlocked = true;
            if (IeEquals(name, L"Ethernet 2")) openKeeps = false;
        }
        check("adapter up allows chosen", open.ready && openAllowed && openBlocked && openKeeps);

        Traffic other = TrafficFor({wifi, up}, L"Wi-Fi");
        bool otherAllowed = false, otherBlocked = false;
        for (const auto& name : other.allowed) if (IeEquals(name, L"Wi-Fi")) otherAllowed = true;
        for (const auto& name : other.blocked) if (IeEquals(name, L"Ethernet 2")) otherBlocked = true;
        check("other card allowed", other.ready && otherAllowed && otherBlocked);

        Traffic unset = TrafficFor({wifi, up}, L"");
        check("unset adapter fails closed", !unset.ready && unset.blocked.size() == 2);

        Adapter ghost{L"fortissl", L"", false, false};
        Traffic missing = TrafficFor({wifi, ghost}, L"fortissl");
        bool hasWifi = false, hasGhost = false;
        for (const auto& name : missing.blocked) {
            if (IeEquals(name, L"Wi-Fi")) hasWifi = true;
            if (IeEquals(name, L"fortissl")) hasGhost = true;
        }
        check("missing vpn stays blocked", !missing.ready && hasWifi && !hasGhost);

        Traffic only = TrafficFor({wifi}, L"Wi-Fi");
        check("only chosen adapter stays open", only.ready && only.blocked.empty());
        Traffic one = TrafficFor({wifi}, L"Other");
        check("single adapter stays whole", one.blocked.size() == 1 && IeEquals(one.blocked[0], L"Wi-Fi"));

        check("deny svchost", !DeniedReason(L"C:\\Windows\\System32\\svchost.exe").empty());
        check("deny openvpn", !DeniedReason(L"C:\\Program Files\\OpenVPN\\bin\\openvpn.exe").empty());
        check("deny notepad system", !DeniedReason(L"C:\\Windows\\System32\\notepad.exe").empty());
        check("allow telegram", DeniedReason(L"C:\\Users\\me\\AppData\\Roaming\\Telegram Desktop\\Telegram.exe").empty());

        check("empty rule unsafe", !RuleIsSafe({}, {L"Ethernet 2"}));
        check("wifi rule safe", RuleIsSafe({L"Wi-Fi"}, {L"Ethernet 2"}));
        check("chosen card in block is unsafe", !RuleIsSafe({L"Wi-Fi", L"Ethernet 2"}, {L"Ethernet 2"}));
        check("same program", SameProgram(L"C:\\Apps\\Telegram.exe", L"c:\\apps\\telegram.exe"));
        check("any program unsafe", !SameProgram(L"Any", L"C:\\Apps\\Telegram.exe"));

        std::wstring root = TempRoot();
        CreateDirectoryW(root.c_str(), nullptr);
        SetPaths(root);
        g_config = DefaultConfig();
        g_config.enabled = true;
        g_config.allowLan = false;
        g_config.apps.push_back({L"1", L"تلگرام", L"C:\\Apps\\Te\"st\\Telegram.exe", L"Ethernet 2", L"{abc}"});
        g_config.apps.push_back({L"2", L"Chrome", L"C:\\Apps\\Chrome.exe", L"Wi-Fi", L""});
        g_config.domainsEnabled = true;
        g_config.domains.push_back({L"d1", L"google.com", L"Ethernet 2", false, L"KS:: d"});
        SaveConfig();
        Config again = ReadConfig();
        check("saved count", again.apps.size() == 2);
        check("saved persian", again.apps.size() == 2 && again.apps[0].name == L"تلگرام");
        check("saved escape", again.apps.size() == 2 && again.apps[0].path == L"C:\\Apps\\Te\"st\\Telegram.exe");
        check("saved enabled", again.enabled);
        check("saved lan", again.allowLan == false);
        check("saved adapter", again.apps.size() == 2 && again.apps[0].adapter == L"Ethernet 2");
        check("saved second adapter", again.apps.size() == 2 && again.apps[1].adapter == L"Wi-Fi");
        check("saved rule", again.apps.size() == 2 && again.apps[0].ruleName == L"{abc}");
        check("saved domains", again.domainsEnabled && again.domains.size() == 1 && again.domains[0].name == L"google.com");
        check("saved domain off", again.domains.size() == 1 && !again.domains[0].enabled && again.domains[0].adapter == L"Ethernet 2");
        check("saved domain rule", again.domains.size() == 1 && again.domains[0].ruleName == L"KS:: d");

        g_config = DefaultConfig();
        SaveConfig();
        Config empty = ReadConfig();
        check("empty apps", empty.apps.empty());
        check("empty stays off", !empty.enabled);
        check("empty domains", empty.domains.empty() && !empty.domainsEnabled);

        Plan upPlan;
        PlanEntry upEntry;
        upEntry.id = L"9";
        upEntry.path = L"C:\\Apps\\Telegram.exe";
        upEntry.adapter = L"Ethernet 2";
        upEntry.blocked = {L"Wi-Fi"};
        upEntry.allowed = {L"Ethernet 2"};
        upPlan.apps.push_back(upEntry);
        Plan downPlan;
        PlanEntry downA = upEntry;
        downA.blocked = {L"Wi-Fi", L"Ethernet 2"};
        downA.allowed.clear();
        PlanEntry downB;
        downB.id = L"10";
        downB.path = L"C:\\Apps\\Chrome.exe";
        downB.adapter = L"Wi-Fi";
        downB.blocked = {L"Ethernet 2"};
        downB.allowed = {L"Wi-Fi"};
        downPlan.apps.push_back(downA);
        downPlan.apps.push_back(downB);
        g_config = DefaultConfig();
        check("signature off", RuleSignature(upPlan) == L"off");
        g_config.enabled = true;
        std::wstring sigA = RuleSignature(upPlan);
        std::wstring sigB = RuleSignature(downPlan);
        check("signature changes with adapter", sigA != sigB && sigA.rfind(L"on|", 0) == 0 && sigA.find(L"telegram.exe|ethernet 2|wi-fi") != std::wstring::npos);
        check("signature lists both programs", sigB.find(L"telegram.exe") != std::wstring::npos && sigB.find(L"chrome.exe") != std::wstring::npos);
        check("signature fails closed", sigB.find(L"telegram.exe|ethernet 2|ethernet 2,wi-fi") != std::wstring::npos);
        Plan noApps;
        std::wstring emptySig = RuleSignature(noApps);
        check("signature empty apps", emptySig.rfind(L"on|", 0) == 0 && emptySig.find(L"telegram.exe") == std::wstring::npos);
        check("normalize domain", NormalizeDomain(L"HTTPS://Google.com/search") == L"google.com");
        check("normalize port", NormalizeDomain(L"google.com:443") == L"google.com");
        check("normalize wildcard", NormalizeDomain(L"*.Google.com.") == L"google.com");
        check("reject short", NormalizeDomain(L"google").empty());
        check("accept ip", NormalizeDomain(L"192.168.111.243") == L"192.168.111.243");
        check("accept public ip", NormalizeDomain(L"1.2.3.4") == L"1.2.3.4");
        check("reject loopback", NormalizeDomain(L"127.0.0.1").empty());
        check("covers www", DomainCovers(L"www.google.com", L"google.com"));
        check("covers apex", DomainCovers(L"google.com", L"google.com"));
        check("not cousin", !DomainCovers(L"notgoogle.com", L"google.com"));
        check("not nested", !DomainCovers(L"google.com.evil.com", L"google.com"));
        g_config.domainsEnabled = true;
        g_config.domains.push_back({L"d1", L"google.com", L"Ethernet 2", true, L""});
        std::wstring upKey = DomainStateKey({wifi, up});
        std::wstring downKey = DomainStateKey({wifi, down});
        check("domain key up", upKey.find(L"google.com|ethernet 2|1|") != std::wstring::npos);
        check("domain key down", downKey.find(L"google.com|ethernet 2|0|") != std::wstring::npos);
        std::wstring withDom = RuleSignature(upPlan);
        check("signature adds domain", withDom.find(L"telegram.exe") != std::wstring::npos && withDom.find(L"google.com") != std::wstring::npos);
        g_config.domains[0].enabled = false;
        check("disabled domain absent", DomainStateKey({wifi, up}).empty());
        g_config.domainsEnabled = false;
        g_config.domains.clear();
        check("signature unchanged without domains", RuleSignature(upPlan) == sigA);

        ULONGLONG started = GetTickCount64();
        std::vector<Adapter> live = LiveAdapters();
        char info[128];
        sprintf_s(info, "INFO  adapters %zu in %llu ms", live.size(), GetTickCount64() - started);
        Out(file, info);

        FirewallReport firewall = FirewallSelfCheck();
        if (firewall.skipped) Out(file, "SKIP  firewall (not admin)");
        else if (firewall.error.empty()) {
            sprintf_s(info, "PASS  firewall roundtrip in %llu ms", firewall.milliseconds);
            Out(file, info);
        } else {
            std::string utf = Utf8FromWide(firewall.error);
            std::string line = "FAIL  firewall " + utf;
            Out(file, line.c_str());
            ++failed;
        }

        g_paths = saved;
        RemoveDirectoryW(root.c_str());
        wchar_t configPath[MAX_PATH];
        swprintf_s(configPath, L"%s\\config.json", root.c_str());
        DeleteFileW(configPath);
        wchar_t logPath[MAX_PATH];
        swprintf_s(logPath, L"%s\\killswitch.log", root.c_str());
        DeleteFileW(logPath);
        RemoveDirectoryW(root.c_str());
    } catch (const KsError& error) {
        std::string line = "FAIL  exception " + Utf8FromWide(error.message);
        Out(file, line.c_str());
        ++failed;
    } catch (...) {
        Out(file, "FAIL  exception");
        ++failed;
    }
    g_paths = saved;
    g_config = savedConfig;
    char result[64];
    sprintf_s(result, "RESULT %d failed", failed);
    Out(file, result);
    if (file) fclose(file);
    return failed;
}
