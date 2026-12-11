#include "ks.h"

#include <iphlpapi.h>

#include <cwctype>

#pragma comment(lib, "iphlpapi.lib")

namespace {

std::wstring Trim(std::wstring text) {
    while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    return text;
}

bool HasRoutableV4(const IP_ADAPTER_ADDRESSES* adapter) {
    for (auto* address = adapter->FirstUnicastAddress; address; address = address->Next) {
        if (!address->Address.lpSockaddr || address->Address.lpSockaddr->sa_family != AF_INET) continue;
        unsigned long ip = ntohl(reinterpret_cast<sockaddr_in*>(address->Address.lpSockaddr)->sin_addr.s_addr);
        if (ip == 0 || ip == 0x7F000001) continue;
        if ((ip & 0xFFFF0000) == 0xA9FE0000) continue;
        return true;
    }
    return false;
}

std::wstring ReadTextFile(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 2 * 1024 * 1024) {
        CloseHandle(file);
        return L"";
    }
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr);
    CloseHandle(file);
    bytes.resize(got);
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE) {
        size_t chars = (bytes.size() - 2) / 2;
        return std::wstring(reinterpret_cast<const wchar_t*>(bytes.data() + 2), chars);
    }
    size_t offset = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) offset = 3;
    if (offset == 3) return WideFromUtf8(bytes.substr(offset));
    int n = MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()), out.data(), n);
    return out;
}

void AddRasNames(std::vector<Adapter>& list) {
    wchar_t appdata[MAX_PATH]{};
    wchar_t programData[MAX_PATH]{};
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    GetEnvironmentVariableW(L"ProgramData", programData, MAX_PATH);
    std::wstring dirs[] = {
        std::wstring(appdata) + L"\\Microsoft\\Network\\Connections\\Pbk",
        std::wstring(programData) + L"\\Microsoft\\Network\\Connections\\Pbk"
    };
    for (const std::wstring& dir : dirs) {
        if (dir.size() < 8) continue;
        std::wstring pattern = dir + L"\\*.pbk";
        WIN32_FIND_DATAW found{};
        HANDLE handle = FindFirstFileW(pattern.c_str(), &found);
        if (handle == INVALID_HANDLE_VALUE) continue;
        do {
            if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring text = ReadTextFile(dir + L"\\" + found.cFileName);
            size_t at = 0;
            while (at < text.size()) {
                size_t end = text.find_first_of(L"\r\n", at);
                std::wstring line = Trim(text.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at));
                if (end == std::wstring::npos) at = text.size();
                else {
                    at = end + 1;
                    if (at < text.size() && text[end] == L'\r' && text[at] == L'\n') ++at;
                }
                if (line.size() < 3 || line.front() != L'[' || line.back() != L']') continue;
                std::wstring name = Trim(line.substr(1, line.size() - 2));
                if (name.empty() || name.find(L'=') != std::wstring::npos) continue;
                bool seen = false;
                for (const auto& row : list) {
                    if (IeEquals(row.name, name)) { seen = true; break; }
                }
                if (seen) continue;
                Adapter row;
                row.name = name;
                row.description = T(L"vpnLabel");
                row.upWithIp = false;
                row.present = false;
                list.push_back(std::move(row));
            }
        } while (FindNextFileW(handle, &found));
        FindClose(handle);
    }
}

}  // namespace

std::vector<Adapter> LiveAdapters() {
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_ALL_INTERFACES;
    ULONG size = 15 * 1024;
    std::vector<unsigned char> buffer(size);
    ULONG result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) throw KsError(Format(T(L"netFail"), HResultText(static_cast<HRESULT>(result))));
    std::vector<Adapter> list;
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next) {
        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (!adapter->FriendlyName || !adapter->FriendlyName[0]) continue;
        Adapter row;
        row.name = adapter->FriendlyName;
        row.description = adapter->Description ? adapter->Description : L"";
        row.present = adapter->OperStatus != IfOperStatusNotPresent;
        row.upWithIp = adapter->OperStatus == IfOperStatusUp && HasRoutableV4(adapter);
        bool seen = false;
        for (const auto& item : list) {
            if (IeEquals(item.name, row.name)) { seen = true; break; }
        }
        if (!seen) list.push_back(std::move(row));
    }
    AddRasNames(list);
    return list;
}
