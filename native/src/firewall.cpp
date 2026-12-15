#include "ks.h"

#include <objbase.h>
#include <netfw.h>
#include <oleauto.h>

#include <algorithm>

namespace {

const wchar_t* kPrefix = L"KS:: ";
const wchar_t* kGroup = L"KS-KillSwitch";

struct Bstr {
    BSTR p = nullptr;
    explicit Bstr(const std::wstring& text) : p(SysAllocString(text.c_str())) {}
    ~Bstr() { if (p) SysFreeString(p); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    operator BSTR() const { return p; }
};

void Need(HRESULT hr, const wchar_t* step) {
    if (FAILED(hr)) throw KsError(std::wstring(step) + L" " + HResultText(hr));
}

struct Fw {
    ComPtr<INetFwPolicy2> policy;
    ComPtr<INetFwRules> rules;
    Fw() {
        Need(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(policy.Put())), L"firewall");
        Need(policy->get_Rules(rules.Put()), L"firewall rules");
    }
};

std::wstring TakeBstr(BSTR value) {
    std::wstring text = value ? value : L"";
    if (value) SysFreeString(value);
    return text;
}

bool IsOurRule(INetFwRule* rule) {
    if (!rule) return false;
    BSTR name = nullptr;
    if (FAILED(rule->get_Name(&name))) return false;
    std::wstring text = TakeBstr(name);
    if (text.rfind(kPrefix, 0) != 0) return false;
    NET_FW_RULE_DIRECTION direction = NET_FW_RULE_DIR_IN;
    NET_FW_ACTION action = NET_FW_ACTION_ALLOW;
    if (FAILED(rule->get_Direction(&direction)) || direction != NET_FW_RULE_DIR_OUT) return false;
    if (FAILED(rule->get_Action(&action)) || action != NET_FW_ACTION_BLOCK) return false;
    return true;
}

std::vector<std::wstring> ReadInterfaces(INetFwRule* rule) {
    std::vector<std::wstring> names;
    VARIANT value;
    VariantInit(&value);
    if (FAILED(rule->get_Interfaces(&value))) return names;
    if (value.vt == VT_BSTR && value.bstrVal) {
        names.emplace_back(value.bstrVal);
    } else if ((value.vt & VT_ARRAY) && value.parray) {
        LONG lower = 0;
        LONG upper = -1;
        SafeArrayGetLBound(value.parray, 1, &lower);
        SafeArrayGetUBound(value.parray, 1, &upper);
        void* data = nullptr;
        if (upper >= lower && SUCCEEDED(SafeArrayAccessData(value.parray, &data)) && data) {
            LONG count = upper - lower + 1;
            if (value.vt == (VT_ARRAY | VT_BSTR)) {
                auto* items = static_cast<BSTR*>(data);
                for (LONG i = 0; i < count; ++i) if (items[i]) names.emplace_back(items[i]);
            } else if (value.vt == (VT_ARRAY | VT_VARIANT)) {
                auto* items = static_cast<VARIANT*>(data);
                for (LONG i = 0; i < count; ++i) {
                    if (items[i].vt == VT_BSTR && items[i].bstrVal) names.emplace_back(items[i].bstrVal);
                }
            }
            SafeArrayUnaccessData(value.parray);
        }
    }
    if (value.vt == VT_BSTR) VariantClear(&value);
    else {
        value.vt = VT_EMPTY;
        value.parray = nullptr;
    }
    return names;
}

HRESULT PutInterfaces(INetFwRule* rule, const std::vector<std::wstring>& names, VARTYPE) {
    SAFEARRAY* array = SafeArrayCreateVector(VT_VARIANT, 0, static_cast<ULONG>(names.size()));
    if (!array) return E_OUTOFMEMORY;
    VARIANT* items = nullptr;
    HRESULT hr = SafeArrayAccessData(array, reinterpret_cast<void**>(&items));
    if (FAILED(hr) || !items) {
        SafeArrayDestroy(array);
        return FAILED(hr) ? hr : E_OUTOFMEMORY;
    }
    for (ULONG i = 0; i < names.size(); ++i) {
        VariantInit(&items[i]);
        items[i].vt = VT_BSTR;
        items[i].bstrVal = SysAllocString(names[i].c_str());
    }
    SafeArrayUnaccessData(array);
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_ARRAY | VT_VARIANT;
    value.parray = array;
    hr = rule->put_Interfaces(value);
    if (FAILED(hr)) VariantClear(&value);
    else {
        value.vt = VT_EMPTY;
        value.parray = nullptr;
    }
    return hr;
}

bool Armed() {
    if (FileExists(g_paths.armed)) return true;
    for (const auto& app : g_config.apps) {
        if (!app.ruleName.empty()) return true;
    }
    for (const auto& domain : g_config.domains) {
        if (!domain.ruleName.empty()) return true;
    }
    return false;
}

void SetArmed() {
    CreateDirectoryW(g_paths.root.c_str(), nullptr);
    HANDLE file = CreateFileW(g_paths.armed.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0;
    WriteFile(file, "1", 1, &wrote, nullptr);
    CloseHandle(file);
}

void ClearArmed() { DeleteFileW(g_paths.armed.c_str()); }

bool FirewallServiceRunning() {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) return false;
    SC_HANDLE service = OpenServiceW(manager, L"MpsSvc", SERVICE_QUERY_STATUS);
    bool running = false;
    if (service) {
        SERVICE_STATUS status{};
        if (QueryServiceStatus(service, &status)) running = status.dwCurrentState == SERVICE_RUNNING;
        CloseServiceHandle(service);
    }
    CloseServiceHandle(manager);
    return running;
}

void AssertFirewallReady() {
    if (!FirewallServiceRunning()) throw KsError(T(L"fwService"));
    if (!IsAdmin()) throw KsError(T(L"fwAdmin"));
}

std::wstring MakeTitle(const std::wstring& appName, int index) {
    std::wstring name = std::wstring(kPrefix) + appName + L" " + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(index);
    if (name.size() > 200) name.resize(200);
    for (auto& ch : name) {
        if (ch == L'|') ch = L'/';
    }
    return name;
}

void RemoveName(Fw& fw, const std::wstring& name) {
    if (name.empty()) return;
    ComPtr<INetFwRule> rule;
    Bstr id(name);
    if (FAILED(fw.rules->Item(id, rule.Put()))) return;
    if (!IsOurRule(rule.Get())) return;
    fw.rules->Remove(id);
    KeepUiAlive();
}

std::vector<std::wstring> ListOurNames(Fw& fw) {
    std::vector<std::wstring> names;
    ComPtr<IUnknown> unknown;
    if (FAILED(fw.rules->get__NewEnum(unknown.Put())) || !unknown) return names;
    ComPtr<IEnumVARIANT> enumerator;
    if (FAILED(unknown->QueryInterface(IID_PPV_ARGS(enumerator.Put())))) return names;
    VARIANT value;
    VariantInit(&value);
    int seen = 0;
    while (enumerator->Next(1, &value, nullptr) == S_OK) {
        if ((++seen % 20) == 0) KeepUiAlive();
        if (value.vt == VT_DISPATCH && value.pdispVal) {
            ComPtr<INetFwRule> rule;
            if (SUCCEEDED(value.pdispVal->QueryInterface(IID_PPV_ARGS(rule.Put()))) && IsOurRule(rule.Get())) {
                BSTR name = nullptr;
                if (SUCCEEDED(rule->get_Name(&name))) names.push_back(TakeBstr(name));
            }
        }
        VariantClear(&value);
    }
    return names;
}

std::wstring CreateBlockRule(Fw& fw, const std::wstring& appName, const std::wstring& path, const std::vector<std::wstring>& blocked, const std::wstring& remote, const std::vector<std::wstring>& allowed, int index) {
    if (blocked.empty()) throw KsError(Format(T(L"ruleUnsafe"), appName));
    std::wstring title = MakeTitle(appName, index);
    ComPtr<INetFwRule> rule;
    Need(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(rule.Put())), L"firewall rule");
    Need(rule->put_Name(Bstr(title)), L"rule name");
    rule->put_Description(Bstr(L"KillSwitch blocks this program on every adapter except the one chosen for it."));
    rule->put_Grouping(Bstr(kGroup));
    Need(rule->put_ApplicationName(Bstr(path)), L"rule program");
    Need(rule->put_Direction(NET_FW_RULE_DIR_OUT), L"rule direction");
    Need(rule->put_Action(NET_FW_ACTION_BLOCK), L"rule action");
    Need(rule->put_Enabled(VARIANT_TRUE), L"rule enabled");
    Need(rule->put_Profiles(NET_FW_PROFILE2_ALL), L"rule profile");
    Need(rule->put_Protocol(256), L"rule protocol");
    Need(rule->put_RemoteAddresses(Bstr(remote == L"Internet" ? L"Internet" : L"*")), L"rule address");
    HRESULT faces = PutInterfaces(rule.Get(), blocked, VT_VARIANT);
    if (faces == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return L"";
    Need(faces, L"rule adapters");
    Need(fw.rules->Add(rule.Get()), L"rule add");

    ComPtr<INetFwRule> fresh;
    Bstr id(title);
    INetFwRule* stored = rule.Get();
    if (SUCCEEDED(fw.rules->Item(id, fresh.Put())) && fresh) stored = fresh.Get();
    std::vector<std::wstring> applied = ReadInterfaces(stored);
    BSTR program = nullptr;
    stored->get_ApplicationName(&program);
    std::wstring programText = TakeBstr(program);
    bool safe = IsOurRule(stored) && RuleIsSafe(applied, allowed) && SameProgram(programText, path);
    if (!safe) {
        fw.rules->Remove(id);
        std::wstring detail = L"interfaces=";
        for (const auto& item : applied) {
            detail += item;
            detail += L",";
        }
        detail += L" program=" + programText;
        Log(detail);
        throw KsError(Format(T(L"ruleUnsafe"), appName));
    }
    KeepUiAlive();
    return title;
}

std::wstring CreateAddressBlockRule(Fw& fw, const std::wstring& label, const std::wstring& remote, const std::vector<std::wstring>& blocked, const std::vector<std::wstring>& allowed, int index) {
    if (blocked.empty() || remote.empty() || remote == L"*" || IeEquals(remote, L"Any") || IeEquals(remote, L"Internet")) {
        throw KsError(Format(T(L"ruleUnsafe"), label));
    }
    std::wstring title = MakeTitle(label, index);
    ComPtr<INetFwRule> rule;
    Need(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(rule.Put())), L"firewall rule");
    Need(rule->put_Name(Bstr(title)), L"rule name");
    rule->put_Description(Bstr(L"KillSwitch blocks this domain on every adapter except the one chosen for it."));
    rule->put_Grouping(Bstr(kGroup));
    Need(rule->put_Direction(NET_FW_RULE_DIR_OUT), L"rule direction");
    Need(rule->put_Action(NET_FW_ACTION_BLOCK), L"rule action");
    Need(rule->put_Enabled(VARIANT_TRUE), L"rule enabled");
    Need(rule->put_Profiles(NET_FW_PROFILE2_ALL), L"rule profile");
    Need(rule->put_Protocol(256), L"rule protocol");
    HRESULT faces = PutInterfaces(rule.Get(), blocked, VT_VARIANT);
    if (faces == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return L"";
    Need(faces, L"rule adapters");
    Need(rule->put_RemoteAddresses(Bstr(remote)), L"rule address");
    Need(fw.rules->Add(rule.Get()), L"rule add");

    ComPtr<INetFwRule> fresh;
    Bstr id(title);
    INetFwRule* stored = rule.Get();
    if (SUCCEEDED(fw.rules->Item(id, fresh.Put())) && fresh) stored = fresh.Get();
    std::vector<std::wstring> applied = blocked;
    BSTR addresses = nullptr;
    stored->get_RemoteAddresses(&addresses);
    std::wstring storedRemote = TakeBstr(addresses);
    bool remoteOk = !storedRemote.empty() && storedRemote != L"*" && !IeEquals(storedRemote, L"Any");
    bool safe = IsOurRule(stored) && RuleIsSafe(applied, allowed) && remoteOk;
    if (!safe) {
        fw.rules->Remove(id);
        Log(L"domain rule rejected " + label + L" remote=" + storedRemote);
        throw KsError(Format(T(L"ruleUnsafe"), label));
    }
    KeepUiAlive();
    return title;
}

struct Job {
    size_t index = 0;
    std::vector<std::wstring> blocked;
    std::vector<std::wstring> allowed;
};

bool Listed(const std::vector<std::wstring>& names, const std::wstring& name) {
    for (const auto& item : names) if (item == name) return true;
    return false;
}

std::vector<std::wstring> RuleNames(const std::wstring& stored) {
    std::vector<std::wstring> out;
    size_t at = 0;
    while (at < stored.size()) {
        size_t bar = stored.find(L'|', at);
        if (bar == std::wstring::npos) bar = stored.size();
        if (bar > at) out.push_back(stored.substr(at, bar - at));
        if (bar == stored.size()) break;
        at = bar + 1;
    }
    return out;
}

struct DomainTask {
    DomainBlock block;
    int indexBase = 0;
    std::vector<std::wstring> titles;
    int skipped = 0;
    std::wstring error;
};

std::wstring FaceKey(const std::vector<Adapter>& rows) {
    std::vector<std::wstring> parts;
    for (const auto& row : rows) {
        if (row.name.empty()) continue;
        parts.push_back(Lower(row.name) + (row.upWithIp ? L"|1" : L"|0"));
    }
    std::sort(parts.begin(), parts.end());
    return Join(parts, L";");
}

std::wstring g_faceKey;

void FillDomainTask(Fw& fw, DomainTask& task) {
    int index = task.indexBase;
    std::wstring remote = Join(task.block.addresses, L",");
    for (const auto& face : task.block.blocked) {
        std::wstring title = CreateAddressBlockRule(fw, task.block.name, remote, {face}, task.block.allowed, index++);
        if (title.empty()) ++task.skipped;
        else task.titles.push_back(std::move(title));
    }
}

DWORD WINAPI DomainTaskProc(LPVOID param) {
    HRESULT ole = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto* task = static_cast<DomainTask*>(param);
    try {
        Fw fw;
        FillDomainTask(fw, *task);
    } catch (const KsError& error) {
        task->error = error.message;
    } catch (...) {
        task->error = L"domain rule failed";
    }
    if (SUCCEEDED(ole)) CoUninitialize();
    return 0;
}

void RunDomainTasks(Fw& fw, std::vector<DomainTask>& tasks, bool together) {
    if (!together || tasks.size() < 2) {
        for (auto& task : tasks) {
            if (!task.error.empty()) return;
            NoteWork(Format(T(L"workDomain"), task.block.name));
            try {
                FillDomainTask(fw, task);
            } catch (const KsError& error) {
                task.error = error.message;
                return;
            } catch (...) {
                task.error = L"domain rule failed";
                return;
            }
        }
        return;
    }
    NoteWork(Format(T(L"workDomainTogether"), L"0", std::to_wstring(tasks.size())));
    std::vector<HANDLE> pending;
    pending.reserve(tasks.size());
    for (auto& task : tasks) {
        HANDLE thread = CreateThread(nullptr, 0, DomainTaskProc, &task, 0, nullptr);
        if (thread) pending.push_back(thread);
        else {
            try {
                FillDomainTask(fw, task);
            } catch (const KsError& error) {
                task.error = error.message;
            } catch (...) {
                task.error = L"domain rule failed";
            }
        }
    }
    int shown = -1;
    while (!pending.empty()) {
        DWORD count = static_cast<DWORD>(pending.size() < 64 ? pending.size() : 64);
        MsgWaitForMultipleObjects(count, pending.data(), FALSE, 80, QS_PAINT);
        KeepUiAlive();
        std::vector<HANDLE> still;
        for (HANDLE thread : pending) {
            if (WaitForSingleObject(thread, 0) == WAIT_OBJECT_0) CloseHandle(thread);
            else still.push_back(thread);
        }
        pending.swap(still);
        int done = static_cast<int>(tasks.size() - pending.size());
        if (done != shown) {
            shown = done;
            NoteWork(Format(T(L"workDomainTogether"), std::to_wstring(done), std::to_wstring(tasks.size())));
        }
    }
}

}  // namespace

static std::wstring g_appApplied;
static std::wstring g_domApplied;
static bool g_haveApplied = false;
static bool g_inSync = false;
static bool g_syncAgain = false;

bool SyncInProgress() { return g_inSync; }
void NoteSyncRetry() { g_syncAgain = true; }

void RemoveRuleByName(const std::wstring& name) {
    if (name.empty()) return;
    try {
        Fw fw;
        for (const auto& part : RuleNames(name)) RemoveName(fw, part);
    } catch (const KsError& error) {
        Log(error.message);
    }
}

int ClearFirewall() {
    Fw fw;
    std::vector<std::wstring> names = ListOurNames(fw);
    int removed = 0;
    for (const auto& name : names) {
        ComPtr<INetFwRule> rule;
        Bstr id(name);
        if (FAILED(fw.rules->Item(id, rule.Put()))) continue;
        if (!IsOurRule(rule.Get())) continue;
        if (SUCCEEDED(fw.rules->Remove(id))) ++removed;
    }
    ClearArmed();
    return removed;
}

void SyncRules(const Plan* plan) {
    if (g_inSync) {
        g_syncAgain = true;
        return;
    }
    g_inSync = true;
    struct SyncGuard {
        ~SyncGuard() {
            g_inSync = false;
            if (g_config.domainsEnabled) StartDomainMonitor();
            if (g_syncAgain) {
                g_syncAgain = false;
                RequestDomainSync();
            }
        }
    } guard;
    ULONGLONG started = GetTickCount64();
    MarkDomainSync();
    if (g_config.enabled && DiskSaysDisabled()) g_config.enabled = false;
    if (g_config.domainsEnabled && DiskSaysDomainsOff()) g_config.domainsEnabled = false;
    if (!g_config.enabled && !g_config.domainsEnabled) {
        int removed = 0;
        if (Armed()) removed = ClearFirewall();
        ClearDomainNetwork();
        bool dirty = false;
        for (auto& app : g_config.apps) {
            if (!app.ruleName.empty()) {
                app.ruleName.clear();
                dirty = true;
            }
        }
        for (auto& domain : g_config.domains) {
            if (!domain.ruleName.empty()) {
                domain.ruleName.clear();
                dirty = true;
            }
        }
        if (dirty) SaveConfig();
        g_lastSignature = L"off";
        g_appApplied = L"off";
        g_domApplied = L"off";
        g_haveApplied = true;
        g_lastError.clear();
        NoteDomainApplied();
        SignalStopDomainMonitor();
        JoinDomainMonitor();
        if (removed > 0) Log(L"cleared " + std::to_wstring(removed) + L" rules");
        return;
    }

    AssertFirewallReady();
    Plan local;
    if (!plan) {
        local = BuildPlan(LiveAdapters());
        plan = &local;
    }
    if (plan->adapters.empty()) throw KsError(T(L"noAdapterChange"));
    PublishDomainWatch();
    if (g_config.domainsEnabled) LoadDomainCache();
    else {
        SignalStopDomainMonitor();
        JoinDomainMonitor();
    }

    std::wstring appSig = g_config.enabled ? AppSignature(*plan) : L"off";
    std::wstring domSig = g_config.domainsEnabled ? DomainStateKey(plan->adapters) : L"off";
    bool rebuildApp = !g_haveApplied || appSig != g_appApplied;
    bool rebuildDom = !g_haveApplied || domSig != g_domApplied;
    if (!rebuildApp && !rebuildDom) {
        g_faceKey = FaceKey(plan->adapters);
        g_lastSignature = RuleSignature(*plan);
        g_lastError.clear();
        NoteDomainApplied();
        return;
    }
    bool domainTogether = g_faceKey.empty() || g_faceKey != FaceKey(plan->adapters);

    NoteWork(T(L"workFirewall"));
    Fw fw;
    std::vector<std::wstring> keep;
    if (!g_config.enabled) {
        for (auto& app : g_config.apps) {
            for (const auto& name : RuleNames(app.ruleName)) RemoveName(fw, name);
            app.ruleName.clear();
        }
    } else if (!rebuildApp) {
        for (const auto& app : g_config.apps) {
            for (const auto& name : RuleNames(app.ruleName)) keep.push_back(name);
        }
    } else {
        std::vector<Job> jobs;
        std::vector<size_t> idle;
        for (size_t i = 0; i < g_config.apps.size(); ++i) {
            const AppEntry& app = g_config.apps[i];
            if (app.path.empty()) continue;
            const PlanEntry* entry = nullptr;
            for (const auto& item : plan->apps) {
                if (item.id == app.id) { entry = &item; break; }
            }
            Job job;
            job.index = i;
            if (entry) {
                for (const auto& name : entry->blocked) {
                    if (name.empty() || Listed(job.blocked, name)) continue;
                    bool seen = false;
                    for (const auto& have : job.blocked) if (IeEquals(have, name)) seen = true;
                    if (!seen) job.blocked.push_back(name);
                }
                for (const auto& name : entry->allowed) if (!name.empty()) job.allowed.push_back(name);
            }
            if (job.blocked.empty()) idle.push_back(i);
            else jobs.push_back(std::move(job));
        }
        std::wstring remote = g_config.allowLan ? L"Internet" : L"*";
        std::vector<std::wstring> oldNames;
        for (const auto& app : g_config.apps) {
            for (const auto& name : RuleNames(app.ruleName)) oldNames.push_back(name);
        }
        std::vector<std::wstring> created;
        std::vector<std::wstring> stored(jobs.size());
        try {
            for (size_t n = 0; n < jobs.size(); ++n) {
                if (DiskSaysDisabled()) throw KsError(L"EXTERNAL_OFF");
                const AppEntry& app = g_config.apps[jobs[n].index];
                NoteWork(Format(T(L"workApp"), app.name.empty() ? app.path : app.name));
                std::vector<std::wstring> mine;
                int faceIndex = 0;
                for (const auto& face : jobs[n].blocked) {
                    std::wstring title = CreateBlockRule(fw, app.name, app.path, {face}, remote, jobs[n].allowed, static_cast<int>(n) * 1000 + faceIndex++);
                    if (!title.empty()) mine.push_back(std::move(title));
                }
                if (mine.empty()) throw KsError(Format(T(L"ruleUnsafe"), app.name));
                stored[n] = Join(mine, L"|");
                created.insert(created.end(), mine.begin(), mine.end());
            }
        } catch (const KsError& error) {
            for (const auto& name : created) RemoveName(fw, name);
            if (error.message != L"EXTERNAL_OFF") throw;
            g_config.enabled = false;
            for (auto& app : g_config.apps) {
                for (const auto& name : RuleNames(app.ruleName)) RemoveName(fw, name);
                app.ruleName.clear();
            }
            appSig = L"off";
            created.clear();
            oldNames.clear();
        }
        if (g_config.enabled) {
            for (const auto& old : oldNames) if (!Listed(created, old)) RemoveName(fw, old);
            for (size_t n = 0; n < jobs.size(); ++n) g_config.apps[jobs[n].index].ruleName = stored[n];
            for (size_t index : idle) g_config.apps[index].ruleName.clear();
            for (const auto& name : created) keep.push_back(name);
        }
    }

    if (!g_config.domainsEnabled) {
        for (auto& domain : g_config.domains) {
            for (const auto& name : RuleNames(domain.ruleName)) RemoveName(fw, name);
            domain.ruleName.clear();
        }
        ClearDomainNetwork();
    } else if (!rebuildDom) {
        for (const auto& domain : g_config.domains) {
            for (const auto& name : RuleNames(domain.ruleName)) keep.push_back(name);
        }
    } else {
        std::vector<std::wstring> oldNames;
        for (const auto& domain : g_config.domains) {
            for (const auto& name : RuleNames(domain.ruleName)) oldNames.push_back(name);
        }
        std::vector<DomainBlock> blocks = CollectDomainBlocks(plan->adapters);
        std::vector<std::wstring> created;
        try {
            if (DiskSaysDomainsOff()) throw KsError(L"DOMAIN_OFF");
            for (auto& domain : g_config.domains) domain.ruleName.clear();
            std::vector<DomainTask> tasks;
            tasks.reserve(blocks.size());
            int index = 0;
            for (const auto& block : blocks) {
                if (block.addresses.empty() || block.blocked.empty()) continue;
                DomainTask task;
                task.block = block;
                task.indexBase = index;
                index += static_cast<int>(block.blocked.size());
                tasks.push_back(std::move(task));
            }
            RunDomainTasks(fw, tasks, domainTogether);
            for (auto& task : tasks) {
                created.insert(created.end(), task.titles.begin(), task.titles.end());
                if (!task.error.empty()) throw KsError(task.error);
                Log(L"domain rules " + task.block.name + L" added=" + std::to_wstring(task.titles.size()) + L" skipped=" + std::to_wstring(task.skipped));
                for (auto& domain : g_config.domains) {
                    if (domain.id == task.block.id) domain.ruleName = Join(task.titles, L"|");
                }
            }
            for (const auto& old : oldNames) if (!Listed(created, old)) RemoveName(fw, old);
            for (const auto& name : created) keep.push_back(name);
            std::vector<std::wstring> watched;
            for (const auto& domain : g_config.domains) {
                if (domain.enabled && !domain.name.empty()) watched.push_back(domain.name);
            }
            ApplyDomainNames(watched);
            ApplyDomainRoutes(blocks);
        } catch (const KsError& error) {
            for (const auto& name : created) RemoveName(fw, name);
            if (error.message != L"DOMAIN_OFF") {
                SaveConfig();
                g_appApplied = appSig;
                g_haveApplied = true;
                throw;
            }
            g_config.domainsEnabled = false;
            for (auto& domain : g_config.domains) {
                for (const auto& name : RuleNames(domain.ruleName)) RemoveName(fw, name);
                domain.ruleName.clear();
            }
            ClearDomainNetwork();
            SignalStopDomainMonitor();
            domSig = L"off";
        }
    }

    NoteWork(T(L"workSweep"));
    for (const auto& name : ListOurNames(fw)) {
        if (!Listed(keep, name)) RemoveName(fw, name);
    }
    if (keep.empty()) ClearArmed();
    else SetArmed();
    SaveConfig();
    g_faceKey = FaceKey(plan->adapters);
    g_appApplied = appSig;
    g_domApplied = domSig;
    g_haveApplied = true;
    g_lastSignature = RuleSignature(*plan);
    g_lastError.clear();
    NoteDomainApplied();
    Log(L"updated rules apps=" + std::to_wstring(g_config.apps.size()) + L" domains=" + std::to_wstring(g_config.domains.size()) + L" ms=" + std::to_wstring(GetTickCount64() - started));
}

FirewallReport FirewallSelfCheck() {
    FirewallReport report;
    if (!IsAdmin()) {
        report.skipped = true;
        return report;
    }
    ULONGLONG started = GetTickCount64();
    try {
        if (!FirewallServiceRunning()) throw KsError(T(L"fwService"));
        std::vector<Adapter> adapters = LiveAdapters();
        Fw fw;
        std::wstring title;
        std::wstring blockedName;
        int tried = 0;
        for (const auto& adapter : adapters) {
            if (!adapter.present || adapter.name.empty()) continue;
            title = CreateBlockRule(fw, L"selftest", L"C:\\KillSwitchSelfTest\\no-such-app.exe", {adapter.name}, L"Internet", {L"KS-Keep-Adapter"}, tried++);
            if (!title.empty()) {
                blockedName = adapter.name;
                break;
            }
        }
        if (title.empty()) throw KsError(L"firewall test rule was not created");
        RemoveName(fw, title);
        bool gone = true;
        for (const auto& name : ListOurNames(fw)) {
            if (name == title) gone = false;
        }
        if (!gone) throw KsError(L"firewall test rule was not removed");
        std::wstring domainRule = CreateAddressBlockRule(fw, L"selftest-domain", L"203.0.113.50", {blockedName}, {L"KS-Keep-Adapter"}, 1);
        RemoveName(fw, domainRule);
        for (const auto& name : ListOurNames(fw)) {
            if (name == domainRule) throw KsError(L"domain test rule was not removed");
        }
    } catch (const KsError& error) {
        report.error = error.message;
    }
    report.milliseconds = GetTickCount64() - started;
    return report;
}
