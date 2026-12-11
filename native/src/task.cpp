#include "ks.h"

#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#include <taskschd.h>
#include <secext.h>

#if !defined(__ILogonTrigger_INTERFACE_DEFINED__)
struct ILogonTrigger : ITrigger {
    virtual HRESULT STDMETHODCALLTYPE get_Delay(BSTR* delay) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Delay(BSTR delay) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_UserId(BSTR* user) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_UserId(BSTR user) = 0;
};
#ifdef __CRT_UUID_DECL
__CRT_UUID_DECL(ILogonTrigger, 0x72dade38, 0xfae4, 0x4b3e, 0xba, 0xf4, 0x5d, 0x00, 0x9a, 0xf0, 0x2b, 0x1c)
#endif
#endif

#pragma comment(lib, "taskschd.lib")
#pragma comment(lib, "secur32.lib")

namespace {

struct Bstr {
    BSTR p = nullptr;
    explicit Bstr(const wchar_t* text) : p(SysAllocString(text ? text : L"")) {}
    ~Bstr() { if (p) SysFreeString(p); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    operator BSTR() const { return p; }
};

std::wstring CurrentUser() {
    wchar_t buffer[512];
    DWORD count = 512;
    if (GetUserNameExW(NameSamCompatible, buffer, &count)) return buffer;
    DWORD local = 256;
    wchar_t name[256];
    if (GetUserNameW(name, &local)) return name;
    return L"";
}

void Need(HRESULT hr, const wchar_t* step) {
    if (FAILED(hr)) throw KsError(std::wstring(step) + L" " + HResultText(hr));
}

}  // namespace

bool IsAdmin() {
    BOOL member = FALSE;
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
    PSID sid = nullptr;
    if (!AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &sid)) return false;
    CheckTokenMembership(nullptr, sid, &member);
    FreeSid(sid);
    return member == TRUE;
}

void RegisterStartup() {
    std::wstring user = CurrentUser();
    std::wstring exe = ExePath();
    ComPtr<ITaskService> service;
    Need(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(service.Put())), L"startup");
    VARIANT empty;
    VariantInit(&empty);
    Need(service->Connect(empty, empty, empty, empty), L"startup connect");
    ComPtr<ITaskFolder> folder;
    Need(service->GetFolder(Bstr(L"\\"), folder.Put()), L"startup folder");
    ComPtr<ITaskDefinition> task;
    Need(service->NewTask(0, task.Put()), L"startup task");

    ComPtr<IRegistrationInfo> info;
    if (SUCCEEDED(task->get_RegistrationInfo(info.Put())) && info) info->put_Author(Bstr(L"KillSwitch"));

    ComPtr<IPrincipal> principal;
    Need(task->get_Principal(principal.Put()), L"startup principal");
    if (!user.empty()) principal->put_UserId(Bstr(user.c_str()));
    principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
    principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);

    ComPtr<ITaskSettings> settings;
    Need(task->get_Settings(settings.Put()), L"startup settings");
    settings->put_StartWhenAvailable(VARIANT_TRUE);
    settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
    settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
    settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
    settings->put_ExecutionTimeLimit(Bstr(L"PT0S"));
    settings->put_AllowDemandStart(VARIANT_TRUE);

    ComPtr<ITriggerCollection> triggers;
    Need(task->get_Triggers(triggers.Put()), L"startup trigger");
    ComPtr<ITrigger> trigger;
    Need(triggers->Create(TASK_TRIGGER_LOGON, trigger.Put()), L"startup trigger");
    ComPtr<ILogonTrigger> logon;
    if (SUCCEEDED(trigger->QueryInterface(IID_PPV_ARGS(logon.Put()))) && logon && !user.empty()) {
        logon->put_UserId(Bstr(user.c_str()));
    }

    ComPtr<IActionCollection> actions;
    Need(task->get_Actions(actions.Put()), L"startup action");
    ComPtr<IAction> action;
    Need(actions->Create(TASK_ACTION_EXEC, action.Put()), L"startup action");
    ComPtr<IExecAction> exec;
    Need(action->QueryInterface(IID_PPV_ARGS(exec.Put())), L"startup exec");
    Need(exec->put_Path(Bstr(exe.c_str())), L"startup path");
    exec->put_Arguments(Bstr(L"--background"));
    exec->put_WorkingDirectory(Bstr(ExeDir().c_str()));

    ComPtr<IRegisteredTask> registered;
    Need(folder->RegisterTaskDefinition(
        Bstr(L"KS-KillSwitch"),
        task.Get(),
        TASK_CREATE_OR_UPDATE,
        empty,
        empty,
        TASK_LOGON_INTERACTIVE_TOKEN,
        empty,
        registered.Put()), L"startup register");
}

void UnregisterStartup() {
    ComPtr<ITaskService> service;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(service.Put()));
    if (FAILED(hr)) return;
    VARIANT empty;
    VariantInit(&empty);
    if (FAILED(service->Connect(empty, empty, empty, empty))) return;
    ComPtr<ITaskFolder> folder;
    if (FAILED(service->GetFolder(Bstr(L"\\"), folder.Put()))) return;
    folder->DeleteTask(Bstr(L"KS-KillSwitch"), 0);
}
