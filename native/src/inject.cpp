#include "inject.h"

#include <tlhelp32.h>

#include <cstdint>
#include <vector>

namespace {

void InjectLog(const std::wstring& line) {
    wchar_t dir[MAX_PATH];
    DWORD count = GetTempPathW(MAX_PATH, dir);
    if (!count || count >= MAX_PATH) return;
    std::wstring path = std::wstring(dir) + L"ksclock-inject.log";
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

InjectCode Fail(InjectCode code, const wchar_t* step) {
    InjectLog(std::wstring(step) + L" code=" + std::to_wstring(static_cast<int>(code)) + L" err=" + std::to_wstring(GetLastError()));
    return code;
}

bool ReadMem(HANDLE process, const void* address, void* out, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(process, address, out, size, &got) && got == size;
}

bool WriteMem(HANDLE process, void* address, const void* data, size_t size) {
    SIZE_T wrote = 0;
    return WriteProcessMemory(process, address, data, size, &wrote) && wrote == size;
}

void AppendBytes(std::vector<unsigned char>& out, std::initializer_list<unsigned char> bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}

void Append32(std::vector<unsigned char>& out, uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<unsigned char>((value >> (8 * i)) & 0xFF));
}

void Append64(std::vector<unsigned char>& out, uint64_t value) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<unsigned char>((value >> (8 * i)) & 0xFF));
}

bool PutRel8(std::vector<unsigned char>& code, size_t at, size_t target) {
    int delta = static_cast<int>(target) - static_cast<int>(at + 1);
    if (delta < -128 || delta > 127) return false;
    code[at] = static_cast<unsigned char>(delta);
    return true;
}

std::vector<unsigned char> BuildStub(uintptr_t dll, uintptr_t loadLibrary, uintptr_t name, uintptr_t getProc, uintptr_t entry) {
    std::vector<unsigned char> code;
#ifdef _WIN64
    AppendBytes(code, {0x48, 0x83, 0xEC, 0x28});
    AppendBytes(code, {0x48, 0xB9});
    Append64(code, dll);
    AppendBytes(code, {0x48, 0xB8});
    Append64(code, loadLibrary);
    AppendBytes(code, {0xFF, 0xD0});
    AppendBytes(code, {0x48, 0x85, 0xC0});
    size_t jumpEmpty = code.size();
    AppendBytes(code, {0x74, 0x00});
    AppendBytes(code, {0x48, 0x89, 0xC1});
    AppendBytes(code, {0x48, 0xBA});
    Append64(code, name);
    AppendBytes(code, {0x48, 0xB8});
    Append64(code, getProc);
    AppendBytes(code, {0xFF, 0xD0});
    AppendBytes(code, {0x48, 0x85, 0xC0});
    size_t jumpMissing = code.size();
    AppendBytes(code, {0x74, 0x00});
    AppendBytes(code, {0xFF, 0xD0});
    size_t skip = code.size();
    if (!PutRel8(code, jumpEmpty + 1, skip) || !PutRel8(code, jumpMissing + 1, skip)) return {};
    AppendBytes(code, {0x48, 0x83, 0xC4, 0x28});
    AppendBytes(code, {0x48, 0xB8});
    Append64(code, entry);
    AppendBytes(code, {0xFF, 0xE0});
#else
    AppendBytes(code, {0x68});
    Append32(code, static_cast<uint32_t>(dll));
    AppendBytes(code, {0xB8});
    Append32(code, static_cast<uint32_t>(loadLibrary));
    AppendBytes(code, {0xFF, 0xD0});
    AppendBytes(code, {0x85, 0xC0});
    size_t jumpEmpty = code.size();
    AppendBytes(code, {0x74, 0x00});
    AppendBytes(code, {0x68});
    Append32(code, static_cast<uint32_t>(name));
    AppendBytes(code, {0x50});
    AppendBytes(code, {0xB8});
    Append32(code, static_cast<uint32_t>(getProc));
    AppendBytes(code, {0xFF, 0xD0});
    AppendBytes(code, {0x85, 0xC0});
    size_t jumpMissing = code.size();
    AppendBytes(code, {0x74, 0x00});
    AppendBytes(code, {0xFF, 0xD0});
    size_t skip = code.size();
    if (!PutRel8(code, jumpEmpty + 1, skip) || !PutRel8(code, jumpMissing + 1, skip)) return {};
    AppendBytes(code, {0xB8});
    Append32(code, static_cast<uint32_t>(entry));
    AppendBytes(code, {0xFF, 0xE0});
#endif
    return code;
}

bool TargetIs32Bit(HANDLE process, bool* is32) {
    BOOL wow = FALSE;
    if (!IsWow64Process(process, &wow)) return false;
    if (wow) {
        *is32 = true;
        return true;
    }
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    *is32 = info.wProcessorArchitecture != PROCESSOR_ARCHITECTURE_AMD64;
    return true;
}

uintptr_t ImageBaseOf(HANDLE process) {
    using QueryFn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    auto query = reinterpret_cast<QueryFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    if (!query) return 0;
    struct Basic {
        LONG exitStatus;
        PVOID peb;
        ULONG_PTR affinity;
        LONG priority;
        ULONG_PTR pid;
        ULONG_PTR parent;
    } basic{};
    if (query(process, 0, &basic, sizeof(basic), nullptr) < 0 || !basic.peb) return 0;
#ifdef _WIN64
    const size_t offset = 0x10;
#else
    const size_t offset = 0x08;
#endif
    uintptr_t image = 0;
    if (!ReadMem(process, static_cast<const unsigned char*>(basic.peb) + offset, &image, sizeof(image))) return 0;
    return image;
}

struct SectionView {
    DWORD virtualAddress = 0;
    DWORD virtualSize = 0;
    DWORD characteristics = 0;
};

bool MarkCallTarget(HANDLE process, uintptr_t address) {
    using SetFn = BOOL(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, void*);
    struct Info {
        ULONG_PTR offset;
        ULONG_PTR flags;
    };
    auto set = reinterpret_cast<SetFn>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "SetProcessValidCallTargets"));
    if (!set) set = reinterpret_cast<SetFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessValidCallTargets"));
    if (!set) return false;
    uintptr_t page = address & ~static_cast<uintptr_t>(0xFFF);
    Info info{};
    info.offset = address - page;
    info.flags = 1;
    return set(process, reinterpret_cast<PVOID>(page), 0x1000, 1, &info) == TRUE;
}

}  // namespace

InjectCode InstallClockLoader(HANDLE process, HANDLE mainThread, const std::wstring& dllPath) {
    if (!process || dllPath.empty()) return Fail(InjectCode::Api, L"argument");
    bool target32 = false;
    if (!TargetIs32Bit(process, &target32)) return Fail(InjectCode::Api, L"wow64");
#ifdef _WIN64
    const bool self32 = false;
#else
    const bool self32 = true;
#endif
    if (target32 != self32) return Fail(InjectCode::Bitness, L"bitness");

    uintptr_t image = ImageBaseOf(process);
    if (!image) return Fail(InjectCode::Image, L"image base");
    LONG lfanew = 0;
    if (!ReadMem(process, reinterpret_cast<void*>(image + 0x3C), &lfanew, sizeof(lfanew)) || lfanew <= 0 || lfanew > 0x1000) {
        return Fail(InjectCode::Image, L"dos header");
    }
    DWORD signature = 0;
    WORD machine = 0;
    WORD sections = 0;
    WORD optionalSize = 0;
    uintptr_t nt = image + static_cast<uintptr_t>(lfanew);
    if (!ReadMem(process, reinterpret_cast<void*>(nt), &signature, sizeof(signature)) || signature != IMAGE_NT_SIGNATURE) {
        return Fail(InjectCode::Image, L"nt signature");
    }
    if (!ReadMem(process, reinterpret_cast<void*>(nt + 4), &machine, sizeof(machine))) return Fail(InjectCode::Image, L"machine");
    if (!ReadMem(process, reinterpret_cast<void*>(nt + 6), &sections, sizeof(sections))) return Fail(InjectCode::Image, L"sections");
    if (!ReadMem(process, reinterpret_cast<void*>(nt + 20), &optionalSize, sizeof(optionalSize))) return Fail(InjectCode::Image, L"optional size");
    bool image32 = machine == IMAGE_FILE_MACHINE_I386;
    if (image32 != self32 || sections == 0 || sections > 96 || optionalSize < 60 || optionalSize > 4096) {
        return Fail(InjectCode::Image, L"unexpected pe");
    }

    uintptr_t optional = nt + 24;
    DWORD entryRva = 0;
    DWORD sectionAlign = 0;
    DWORD imageSize = 0;
    if (!ReadMem(process, reinterpret_cast<void*>(optional + 16), &entryRva, sizeof(entryRva))) return Fail(InjectCode::Entry, L"entry");
    if (!ReadMem(process, reinterpret_cast<void*>(optional + 32), &sectionAlign, sizeof(sectionAlign))) return Fail(InjectCode::Image, L"align");
    if (!ReadMem(process, reinterpret_cast<void*>(optional + 56), &imageSize, sizeof(imageSize))) return Fail(InjectCode::Image, L"size");
    if (!entryRva || !sectionAlign || !imageSize || entryRva >= imageSize) return Fail(InjectCode::Entry, L"entry range");

    auto sample = BuildStub(1, 1, 1, 1, 1);
    if (sample.empty()) return Fail(InjectCode::Write, L"stub");
    const size_t stubSize = sample.size();

    uintptr_t sectionTable = optional + optionalSize;
    std::vector<SectionView> views(sections);
    DWORD nextStart = imageSize;
    for (WORD i = 0; i < sections; ++i) {
        uintptr_t row = sectionTable + static_cast<uintptr_t>(i) * sizeof(IMAGE_SECTION_HEADER);
        IMAGE_SECTION_HEADER header{};
        if (!ReadMem(process, reinterpret_cast<void*>(row), &header, sizeof(header))) return Fail(InjectCode::Image, L"section");
        views[i].virtualAddress = header.VirtualAddress;
        views[i].virtualSize = header.Misc.VirtualSize;
        views[i].characteristics = header.Characteristics;
    }

    uintptr_t cave = 0;
    for (const SectionView& view : views) {
        if ((view.characteristics & IMAGE_SCN_MEM_EXECUTE) == 0) continue;
        DWORD end = view.virtualAddress + ((view.virtualSize + sectionAlign - 1) & ~(sectionAlign - 1));
        for (const SectionView& other : views) {
            if (other.virtualAddress > view.virtualAddress && other.virtualAddress < end) end = other.virtualAddress;
        }
        if (end > imageSize) end = imageSize;
        DWORD start = (view.virtualAddress + view.virtualSize + 15) & ~15u;
        if (end < start || static_cast<size_t>(end - start) < stubSize) continue;
        std::vector<unsigned char> padding(stubSize);
        uintptr_t candidate = image + start;
        if (!ReadMem(process, reinterpret_cast<void*>(candidate), padding.data(), padding.size())) continue;
        bool empty = true;
        for (unsigned char byte : padding) {
            if (byte != 0x00 && byte != 0xCC) { empty = false; break; }
        }
        if (!empty) continue;
        cave = candidate;
        break;
    }
    bool allocated = false;
    if (!cave) {
        SYSTEM_INFO sys{};
        GetSystemInfo(&sys);
        uintptr_t limit = image + 0x70000000ULL;
        uintptr_t userMax = reinterpret_cast<uintptr_t>(sys.lpMaximumApplicationAddress);
        if (limit > userMax) limit = userMax;
        uintptr_t cursor = (image + imageSize + 0xFFFFULL) & ~0xFFFFULL;
        for (int i = 0; i < 512 && cursor + stubSize < limit; ++i, cursor += 0x10000) {
            void* mem = VirtualAllocEx(process, reinterpret_cast<void*>(cursor), stubSize + 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (mem) {
                cave = reinterpret_cast<uintptr_t>(mem);
                allocated = true;
                break;
            }
        }
    }
    if (!cave) return Fail(InjectCode::Cave, L"no cave");

    size_t pathBytes = (dllPath.size() + 1) * sizeof(wchar_t);
    const char exportName[] = "KsClockApply";
    size_t dataSize = pathBytes + sizeof(exportName);
    void* remoteData = VirtualAllocEx(process, nullptr, dataSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteData) return Fail(InjectCode::Alloc, L"data");
    if (!WriteMem(process, remoteData, dllPath.c_str(), pathBytes)) return Fail(InjectCode::Write, L"path");
    if (!WriteMem(process, static_cast<unsigned char*>(remoteData) + pathBytes, exportName, sizeof(exportName))) return Fail(InjectCode::Write, L"name");

    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    auto loadLibrary = reinterpret_cast<uintptr_t>(GetProcAddress(kernel, "LoadLibraryW"));
    auto getProc = reinterpret_cast<uintptr_t>(GetProcAddress(kernel, "GetProcAddress"));
    if (!loadLibrary || !getProc) return Fail(InjectCode::Api, L"loader api");
    std::vector<unsigned char> stub = BuildStub(
        reinterpret_cast<uintptr_t>(remoteData),
        loadLibrary,
        reinterpret_cast<uintptr_t>(remoteData) + pathBytes,
        getProc,
        image + entryRva);
    if (stub.size() != stubSize) return Fail(InjectCode::Write, L"stub size");

    DWORD old = 0;
    if (!VirtualProtectEx(process, reinterpret_cast<void*>(cave), stub.size(), PAGE_EXECUTE_READWRITE, &old)) {
        return Fail(InjectCode::Write, L"protect cave");
    }
    if (!WriteMem(process, reinterpret_cast<void*>(cave), stub.data(), stub.size())) return Fail(InjectCode::Write, L"write cave");
    DWORD restore = allocated ? PAGE_EXECUTE_READ : (old ? old : PAGE_EXECUTE_READ);
    DWORD ignored = 0;
    VirtualProtectEx(process, reinterpret_cast<void*>(cave), stub.size(), restore, &ignored);
    FlushInstructionCache(process, reinterpret_cast<void*>(cave), stub.size());
    MarkCallTarget(process, cave);

    DWORD newRva = static_cast<DWORD>(cave - image);
    if (static_cast<uintptr_t>(newRva) != cave - image) return Fail(InjectCode::Cave, L"rva");
    uintptr_t field = image + static_cast<uintptr_t>(lfanew) + 40;
    DWORD previous = 0;
    if (!VirtualProtectEx(process, reinterpret_cast<void*>(field), sizeof(newRva), PAGE_READWRITE, &previous)) {
        return Fail(InjectCode::Entry, L"protect entry");
    }
    bool wrote = WriteMem(process, reinterpret_cast<void*>(field), &newRva, sizeof(newRva));
    VirtualProtectEx(process, reinterpret_cast<void*>(field), sizeof(newRva), previous, &ignored);
    if (!wrote) return Fail(InjectCode::Entry, L"write entry");
    bool openedThread = false;
    HANDLE thread = mainThread;
    if (!thread) {
        DWORD pid = GetProcessId(process);
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            THREADENTRY32 item{};
            item.dwSize = sizeof(item);
            if (Thread32First(snap, &item)) {
                do {
                    if (item.th32OwnerProcessID == pid) {
                        thread = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, item.th32ThreadID);
                        openedThread = thread != nullptr;
                        break;
                    }
                } while (Thread32Next(snap, &item));
            }
            CloseHandle(snap);
        }
    }
    if (thread) {
        alignas(16) CONTEXT context{};
        context.ContextFlags = CONTEXT_FULL;
        uintptr_t original = image + entryRva;
        if (GetThreadContext(thread, &context)) {
#ifdef _WIN64
            InjectLog(L"rip=" + std::to_wstring(context.Rip) + L" rcx=" + std::to_wstring(context.Rcx) + L" entry=" + std::to_wstring(original));
            bool changed = false;
            if (context.Rip == original) {
                context.Rip = cave;
                changed = true;
            }
            if (context.Rcx == original) {
                context.Rcx = cave;
                changed = true;
            }
#else
            InjectLog(L"eip=" + std::to_wstring(context.Eip) + L" eax=" + std::to_wstring(context.Eax) + L" entry=" + std::to_wstring(original));
            bool changed = false;
            if (context.Eip == original) {
                context.Eip = static_cast<DWORD>(cave);
                changed = true;
            }
            if (context.Eax == original) {
                context.Eax = static_cast<DWORD>(cave);
                changed = true;
            }
#endif
            if (changed && !SetThreadContext(thread, &context)) InjectLog(L"set context err=" + std::to_wstring(GetLastError()));
            else if (!changed) InjectLog(L"context did not point at the entry");
        } else {
            InjectLog(L"get context err=" + std::to_wstring(GetLastError()));
        }
        if (openedThread) CloseHandle(thread);
    }
    InjectLog(L"ok cave=" + std::to_wstring(cave) + L" entry=" + std::to_wstring(entryRva) + L" dll=" + dllPath);
    return InjectCode::Ok;
}
