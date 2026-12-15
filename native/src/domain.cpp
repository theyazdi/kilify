#include "ks.h"

#include <iphlpapi.h>
#include <netioapi.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <vector>

namespace {

constexpr wchar_t kNrpt[] = L"SYSTEM\\CurrentControlSet\\Services\\Dnscache\\Parameters\\DnsPolicyConfig";
constexpr wchar_t kMark[] = L"KS-KillSwitch-Domain";
constexpr size_t kMaxIps = 32;
constexpr size_t kMaxNames = 24;

struct Bag {
    std::wstring id;
    std::vector<std::wstring> names;
    std::vector<std::wstring> ips;
};

struct Watch {
    std::wstring id;
    std::wstring name;
    std::wstring adapter;
};

struct SavedRoute {
    int family = 0;
    std::wstring dest;
    std::wstring hop;
    unsigned long long luid = 0;
};

std::mutex g_cacheMu;
std::vector<Bag> g_bags;
std::mutex g_watchMu;
std::vector<Watch> g_watch;
std::atomic<unsigned> g_watchGen{0};
std::atomic<bool> g_stop{true};
std::atomic<bool> g_running{false};
std::atomic<bool> g_dnsUp{false};
std::atomic<int> g_waiting{0};
std::atomic<unsigned> g_ipGen{1};
std::atomic<unsigned> g_syncSeen{1};
std::atomic<unsigned> g_syncCovered{1};
std::atomic<uintptr_t> g_hwnd{0};
bool g_workerSync = false;
HANDLE g_thread = nullptr;
DWORD g_workerId = 0;
bool g_wsa = false;
HANDLE g_appliedEvent = nullptr;
std::vector<std::wstring> g_nrptApplied;

void EnsureWinsock() {
    if (g_wsa) return;
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) g_wsa = true;
}

std::wstring Trim(std::wstring text) {
    while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    return text;
}

std::wstring ToAscii(const std::wstring& text) {
    bool plain = true;
    for (wchar_t ch : text) {
        if (ch > 127) plain = false;
    }
    if (plain) return text;
    HMODULE lib = LoadLibraryW(L"normaliz.dll");
    if (!lib) return L"";
    auto idn = reinterpret_cast<int (WINAPI*)(DWORD, LPCWSTR, int, LPWSTR, int)>(GetProcAddress(lib, "IdnToAscii"));
    if (!idn) {
        FreeLibrary(lib);
        return L"";
    }
    int n = idn(0, text.c_str(), -1, nullptr, 0);
    if (n <= 1) {
        FreeLibrary(lib);
        return L"";
    }
    std::wstring out(static_cast<size_t>(n), L'\0');
    if (idn(0, text.c_str(), -1, out.data(), n) <= 1) {
        FreeLibrary(lib);
        return L"";
    }
    FreeLibrary(lib);
    out.resize(wcslen(out.c_str()));
    return out;
}

bool IsIpv4Text(const std::wstring& text) {
    IN_ADDR addr{};
    std::string ascii = Utf8FromWide(text);
    return inet_pton(AF_INET, ascii.c_str(), &addr) == 1;
}

bool IsIpv6Text(const std::wstring& text) {
    IN6_ADDR addr{};
    std::string ascii = Utf8FromWide(text);
    return inet_pton(AF_INET6, ascii.c_str(), &addr) == 1;
}

bool GoodLabel(const std::wstring& label) {
    if (label.empty() || label.size() > 63) return false;
    if (label.front() == L'-' || label.back() == L'-') return false;
    for (wchar_t ch : label) {
        bool ok = (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') || ch == L'-';
        if (!ok) return false;
    }
    return true;
}

bool PublicV4(const IN_ADDR& addr) {
    unsigned long ip = ntohl(addr.s_addr);
    if (ip == 0 || ip == 0xFFFFFFFF) return false;
    if ((ip >> 24) == 127 || (ip >> 24) == 0) return false;
    if ((ip >> 16) == 0xA9FE) return false;
    if ((ip & 0xF0000000) == 0xE0000000) return false;
    return true;
}

bool PublicV6(const IN6_ADDR& addr) {
    bool any = false;
    for (unsigned char b : addr.u.Byte) if (b) any = true;
    if (!any) return false;
    if (addr.u.Byte[0] == 0xFF) return false;
    if (addr.u.Byte[0] == 0xFE && (addr.u.Byte[1] & 0xC0) == 0x80) return false;
    if (addr.u.Byte[0] == 0 && addr.u.Byte[1] == 0 && addr.u.Byte[15] == 1) return false;
    return true;
}

std::wstring TextV4(const IN_ADDR& addr) {
    char buf[INET_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET, &addr, buf, sizeof(buf))) return L"";
    return WideFromUtf8(buf);
}

std::wstring TextV6(const IN6_ADDR& addr) {
    char buf[INET6_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET6, &addr, buf, sizeof(buf))) return L"";
    return Lower(WideFromUtf8(buf));
}

std::wstring RoutePath() {
    return g_paths.root + L"\\domain-routes.txt";
}

std::wstring CachePath() {
    return g_paths.root + L"\\domain-cache.txt";
}

void FlushResolver() {
    HMODULE lib = LoadLibraryW(L"dnsapi.dll");
    if (!lib) return;
    auto flush = reinterpret_cast<BOOL (WINAPI*)()>(GetProcAddress(lib, "DnsFlushResolverCache"));
    if (flush) flush();
    FreeLibrary(lib);
}

std::vector<std::wstring> Split(const std::wstring& text, wchar_t sep) {
    std::vector<std::wstring> out;
    size_t at = 0;
    while (at <= text.size()) {
        size_t next = text.find(sep, at);
        if (next == std::wstring::npos) next = text.size();
        out.push_back(text.substr(at, next - at));
        if (next == text.size()) break;
        at = next + 1;
    }
    return out;
}

void SaveCacheLocked() {
    CreateDirectoryW(g_paths.root.c_str(), nullptr);
    HANDLE file = CreateFileW(CachePath().c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    std::wstring text;
    for (const auto& bag : g_bags) {
        text += L"ip " + bag.id;
        for (const auto& ip : bag.ips) text += L" " + ip;
        text += L"\r\nname " + bag.id;
        for (const auto& name : bag.names) text += L" " + name;
        text += L"\r\n";
    }
    std::string utf8 = Utf8FromWide(text);
    DWORD wrote = 0;
    if (!utf8.empty()) WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
    CloseHandle(file);
}

void LoadCache() {
    HANDLE file = CreateFileW(CachePath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 1024 * 1024) {
        CloseHandle(file);
        return;
    }
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr);
    CloseHandle(file);
    bytes.resize(got);
    std::wstring text = WideFromUtf8(bytes);
    std::lock_guard<std::mutex> lock(g_cacheMu);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find_first_of(L"\r\n", at);
        std::wstring line = Trim(text.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at));
        if (end == std::wstring::npos) at = text.size();
        else {
            at = end + 1;
            if (at < text.size() && text[end] == L'\r' && text[at] == L'\n') ++at;
        }
        if (line.size() < 4) continue;
        bool ips = line.rfind(L"ip ", 0) == 0;
        bool names = line.rfind(L"name ", 0) == 0;
        if (!ips && !names) continue;
        std::wstring rest = line.substr(ips ? 3 : 5);
        std::vector<std::wstring> parts = Split(rest, L' ');
        if (parts.empty() || parts[0].empty()) continue;
        Bag* bag = nullptr;
        for (auto& item : g_bags) {
            if (item.id == parts[0]) bag = &item;
        }
        if (!bag) {
            g_bags.push_back(Bag{});
            bag = &g_bags.back();
            bag->id = parts[0];
        }
        for (size_t i = 1; i < parts.size(); ++i) {
            if (parts[i].empty()) continue;
            auto& dest = ips ? bag->ips : bag->names;
            bool seen = false;
            for (const auto& have : dest) if (have == parts[i]) seen = true;
            if (!seen && dest.size() < (ips ? kMaxIps : kMaxNames)) dest.push_back(parts[i]);
        }
    }
}

std::vector<std::wstring> IpsFor(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(g_cacheMu);
    for (const auto& bag : g_bags) {
        if (bag.id == id) return bag.ips;
    }
    return {};
}

bool Remember(const std::wstring& id, const std::wstring& name, const std::vector<std::wstring>& ips) {
    if (id.empty()) return false;
    std::lock_guard<std::mutex> lock(g_cacheMu);
    Bag* bag = nullptr;
    for (auto& item : g_bags) {
        if (item.id == id) bag = &item;
    }
    if (!bag) {
        g_bags.push_back(Bag{});
        bag = &g_bags.back();
        bag->id = id;
    }
    bool changed = false;
    if (!name.empty()) {
        bool seen = false;
        for (const auto& have : bag->names) if (have == name) seen = true;
        if (!seen && bag->names.size() < kMaxNames) {
            bag->names.push_back(name);
            changed = true;
        }
    }
    bool ipChanged = false;
    for (const auto& ip : ips) {
        if (ip.empty()) continue;
        bool seen = false;
        for (const auto& have : bag->ips) if (have == ip) seen = true;
        if (seen) continue;
        if (bag->ips.size() >= kMaxIps) bag->ips.erase(bag->ips.begin());
        bag->ips.push_back(ip);
        ipChanged = true;
    }
    if (changed || ipChanged) SaveCacheLocked();
    if (ipChanged) g_ipGen.fetch_add(1);
    return ipChanged;
}

std::vector<std::wstring> NamesFor(const std::wstring& id, const std::wstring& apex) {
    std::vector<std::wstring> names;
    auto add = [&](const std::wstring& name) {
        if (name.empty()) return;
        for (const auto& have : names) if (have == name) return;
        names.push_back(name);
    };
    add(apex);
    if (apex.rfind(L"www.", 0) != 0) add(L"www." + apex);
    std::lock_guard<std::mutex> lock(g_cacheMu);
    for (const auto& bag : g_bags) {
        if (bag.id != id) continue;
        for (const auto& name : bag.names) add(name);
    }
    return names;
}

struct Nic {
    bool found = false;
    bool up = false;
    NET_LUID luid{};
    IN_ADDR v4{};
    bool hasV4 = false;
    unsigned prefix4 = 0;
    IN_ADDR gw4{};
    bool hasGw4 = false;
    IN6_ADDR v6{};
    bool hasV6 = false;
    IN6_ADDR gw6{};
    bool hasGw6 = false;
    std::vector<std::string> dns4;
};

bool RoutableV4(const IP_ADAPTER_ADDRESSES* adapter, IN_ADDR& out, unsigned& prefix) {
    for (auto* address = adapter->FirstUnicastAddress; address; address = address->Next) {
        if (!address->Address.lpSockaddr || address->Address.lpSockaddr->sa_family != AF_INET) continue;
        IN_ADDR ip = reinterpret_cast<sockaddr_in*>(address->Address.lpSockaddr)->sin_addr;
        if (!PublicV4(ip) && ntohl(ip.s_addr) != 0) {
            unsigned long host = ntohl(ip.s_addr);
            bool local = (host >> 24) == 10 || (host >> 20) == 0xAC1 || (host >> 16) == 0xC0A8;
            if (!local && !PublicV4(ip)) continue;
        }
        if (ntohl(ip.s_addr) == 0 || (ntohl(ip.s_addr) >> 24) == 127) continue;
        if ((ntohl(ip.s_addr) >> 16) == 0xA9FE) continue;
        out = ip;
        prefix = address->OnLinkPrefixLength;
        if (prefix > 32) prefix = 32;
        return true;
    }
    return false;
}

bool OnLink4(const Nic& nic, const std::wstring& dest) {
    if (!nic.hasV4 || nic.prefix4 == 0 || nic.prefix4 > 32) return false;
    IN_ADDR addr{};
    if (inet_pton(AF_INET, Utf8FromWide(dest).c_str(), &addr) != 1) return false;
    unsigned long mask = nic.prefix4 == 32 ? 0xFFFFFFFFu : (0xFFFFFFFFu << (32 - nic.prefix4));
    return (ntohl(nic.v4.s_addr) & mask) == (ntohl(addr.s_addr) & mask);
}

Nic FindNic(const std::wstring& friendly) {
    Nic nic;
    if (friendly.empty()) return nic;
    ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_INCLUDE_ALL_INTERFACES;
    ULONG size = 24 * 1024;
    std::vector<unsigned char> buffer(size);
    ULONG result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) return nic;
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next) {
        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (!adapter->FriendlyName || !IeEquals(adapter->FriendlyName, friendly)) continue;
        nic.found = true;
        nic.luid = adapter->Luid;
        unsigned prefix = 0;
        nic.up = adapter->OperStatus == IfOperStatusUp && RoutableV4(adapter, nic.v4, prefix);
        nic.prefix4 = prefix;
        nic.hasV4 = nic.v4.s_addr != 0;
        if (!nic.hasV4) {
            prefix = 0;
            RoutableV4(adapter, nic.v4, prefix);
            nic.prefix4 = prefix;
        }
        nic.hasV4 = nic.v4.s_addr != 0;
        for (auto* gate = adapter->FirstGatewayAddress; gate; gate = gate->Next) {
            if (!gate->Address.lpSockaddr) continue;
            if (!nic.hasGw4 && gate->Address.lpSockaddr->sa_family == AF_INET) {
                nic.gw4 = reinterpret_cast<sockaddr_in*>(gate->Address.lpSockaddr)->sin_addr;
                nic.hasGw4 = nic.gw4.s_addr != 0;
            }
            if (!nic.hasGw6 && gate->Address.lpSockaddr->sa_family == AF_INET6) {
                nic.gw6 = reinterpret_cast<sockaddr_in6*>(gate->Address.lpSockaddr)->sin6_addr;
                nic.hasGw6 = PublicV6(nic.gw6);
            }
        }
        for (auto* address = adapter->FirstUnicastAddress; address; address = address->Next) {
            if (!nic.hasV6 && address->Address.lpSockaddr && address->Address.lpSockaddr->sa_family == AF_INET6) {
                IN6_ADDR ip = reinterpret_cast<sockaddr_in6*>(address->Address.lpSockaddr)->sin6_addr;
                if (PublicV6(ip)) {
                    nic.v6 = ip;
                    nic.hasV6 = true;
                }
            }
        }
        for (auto* dns = adapter->FirstDnsServerAddress; dns; dns = dns->Next) {
            if (!dns->Address.lpSockaddr || dns->Address.lpSockaddr->sa_family != AF_INET) continue;
            IN_ADDR ip = reinterpret_cast<sockaddr_in*>(dns->Address.lpSockaddr)->sin_addr;
            std::wstring text = TextV4(ip);
            if (text.empty() || text == L"127.0.0.1" || text == L"0.0.0.0") continue;
            nic.dns4.push_back(Utf8FromWide(text));
        }
        break;
    }
    return nic;
}

std::wstring GatewayFor(const NET_LUID& luid, ADDRESS_FAMILY family) {
    MIB_IPFORWARD_TABLE2* table = nullptr;
    if (GetIpForwardTable2(family, &table) != NO_ERROR || !table) return L"";
    ULONG bestLen = 0xFFFFFFFF;
    ULONG bestMetric = 0xFFFFFFFF;
    std::wstring best;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IPFORWARD_ROW2& row = table->Table[i];
        if (row.InterfaceLuid.Value != luid.Value) continue;
        unsigned maxLen = family == AF_INET6 ? 128u : 32u;
        if (row.DestinationPrefix.PrefixLength >= maxLen) continue;
        std::wstring hop;
        if (family == AF_INET6) {
            const IN6_ADDR& addr = row.NextHop.Ipv6.sin6_addr;
            bool any = false;
            for (unsigned char b : addr.u.Byte) if (b) any = true;
            if (!any || addr.u.Byte[0] == 0xFF) continue;
            hop = TextV6(addr);
        } else {
            if (row.NextHop.Ipv4.sin_addr.s_addr == 0) continue;
            hop = TextV4(row.NextHop.Ipv4.sin_addr);
        }
        if (hop.empty()) continue;
        if (row.DestinationPrefix.PrefixLength < bestLen || (row.DestinationPrefix.PrefixLength == bestLen && row.Metric < bestMetric)) {
            bestLen = row.DestinationPrefix.PrefixLength;
            bestMetric = row.Metric;
            best = hop;
        }
    }
    FreeMibTable(table);
    return best;
}

std::vector<std::string> Upstreams(const Nic& nic, bool useNic) {
    std::vector<std::string> out;
    auto add = [&](const std::string& ip) {
        if (ip.empty() || ip == "127.0.0.1") return;
        for (const auto& have : out) if (have == ip) return;
        out.push_back(ip);
    };
    if (useNic) {
        for (const auto& ip : nic.dns4) add(ip);
    }
    add("1.1.1.1");
    add("8.8.8.8");
    add("9.9.9.9");
    return out;
}

void Write16(std::vector<unsigned char>& packet, uint16_t value) {
    packet.push_back(static_cast<unsigned char>(value >> 8));
    packet.push_back(static_cast<unsigned char>(value & 0xFF));
}

uint16_t Read16(const unsigned char* data) {
    return static_cast<uint16_t>((data[0] << 8) | data[1]);
}

bool ReadName(const unsigned char* packet, size_t size, size_t& offset, std::string& name) {
    size_t pos = offset;
    bool moved = false;
    name.clear();
    for (int hop = 0; hop < 16; ++hop) {
        if (pos >= size) return false;
        unsigned len = packet[pos];
        if (len == 0) {
            if (!moved) offset = pos + 1;
            return true;
        }
        if ((len & 0xC0) == 0xC0) {
            if (pos + 1 >= size) return false;
            if (!moved) offset = pos + 2;
            moved = true;
            pos = ((len & 0x3F) << 8) | packet[pos + 1];
            continue;
        }
        if (len & 0xC0) return false;
        if (pos + 1 + len > size) return false;
        if (!name.empty()) name.push_back('.');
        name.append(reinterpret_cast<const char*>(packet + pos + 1), len);
        pos += 1 + len;
        if (!moved) offset = pos;
    }
    return false;
}

std::vector<unsigned char> BuildQuery(const std::string& host, uint16_t type) {
    std::vector<unsigned char> packet;
    Write16(packet, static_cast<uint16_t>(GetTickCount() & 0xFFFF));
    Write16(packet, 0x0100);
    Write16(packet, 1);
    Write16(packet, 0);
    Write16(packet, 0);
    Write16(packet, 0);
    size_t at = 0;
    while (at < host.size()) {
        size_t dot = host.find('.', at);
        if (dot == std::string::npos) dot = host.size();
        size_t len = dot - at;
        if (len == 0 || len > 63) return {};
        packet.push_back(static_cast<unsigned char>(len));
        packet.insert(packet.end(), host.begin() + static_cast<std::ptrdiff_t>(at), host.begin() + static_cast<std::ptrdiff_t>(dot));
        at = dot + (dot < host.size() ? 1 : 0);
        if (dot == host.size()) break;
    }
    packet.push_back(0);
    Write16(packet, type);
    Write16(packet, 1);
    return packet;
}

struct Parsed {
    std::vector<std::wstring> ips;
    std::string cname;
};

Parsed ParseRecords(const unsigned char* packet, size_t size) {
    Parsed parsed;
    if (size < 12) return parsed;
    uint16_t qd = Read16(packet + 4);
    uint16_t an = Read16(packet + 6);
    uint16_t ns = Read16(packet + 8);
    uint16_t ar = Read16(packet + 10);
    size_t offset = 12;
    for (uint16_t i = 0; i < qd; ++i) {
        std::string name;
        if (!ReadName(packet, size, offset, name) || offset + 4 > size) return parsed;
        offset += 4;
    }
    uint32_t total = static_cast<uint32_t>(an) + ns + ar;
    for (uint32_t i = 0; i < total; ++i) {
        std::string name;
        if (!ReadName(packet, size, offset, name) || offset + 10 > size) return parsed;
        uint16_t type = Read16(packet + offset);
        uint16_t rdlen = Read16(packet + offset + 8);
        offset += 10;
        if (offset + rdlen > size) return parsed;
        if (type == 1 && rdlen == 4) {
            IN_ADDR addr{};
            memcpy(&addr, packet + offset, 4);
            if (PublicV4(addr)) {
                std::wstring text = TextV4(addr);
                if (!text.empty()) parsed.ips.push_back(text);
            }
        } else if (type == 28 && rdlen == 16) {
            IN6_ADDR addr{};
            memcpy(&addr, packet + offset, 16);
            if (PublicV6(addr)) {
                std::wstring text = TextV6(addr);
                if (!text.empty()) parsed.ips.push_back(text);
            }
        } else if (type == 5 && parsed.cname.empty()) {
            size_t nameAt = offset;
            std::string target;
            if (ReadName(packet, size, nameAt, target)) parsed.cname = target;
        }
        offset += rdlen;
    }
    std::sort(parsed.ips.begin(), parsed.ips.end());
    parsed.ips.erase(std::unique(parsed.ips.begin(), parsed.ips.end()), parsed.ips.end());
    return parsed;
}

std::vector<unsigned char> Exchange(const std::string& upstream, const std::string& bindIp, const std::vector<unsigned char>& query) {
    if (query.size() < 2) return {};
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) return {};
    DWORD timeout = 1200;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    if (!bindIp.empty()) {
        sockaddr_in local{};
        local.sin_family = AF_INET;
        inet_pton(AF_INET, bindIp.c_str(), &local.sin_addr);
        local.sin_port = 0;
        if (bind(sock, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
            closesocket(sock);
            sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (sock == INVALID_SOCKET) return {};
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        }
    }
    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(53);
    if (inet_pton(AF_INET, upstream.c_str(), &dest.sin_addr) != 1) {
        closesocket(sock);
        return {};
    }
    if (sendto(sock, reinterpret_cast<const char*>(query.data()), static_cast<int>(query.size()), 0, reinterpret_cast<sockaddr*>(&dest), sizeof(dest)) <= 0) {
        closesocket(sock);
        return {};
    }
    unsigned char buf[2048];
    int got = recvfrom(sock, reinterpret_cast<char*>(buf), sizeof(buf), 0, nullptr, nullptr);
    closesocket(sock);
    if (got < 12 || buf[0] != query[0] || buf[1] != query[1]) return {};
    return std::vector<unsigned char>(buf, buf + got);
}

std::vector<std::wstring> ResolveHost(const std::wstring& host, const std::vector<std::string>& upstream, const std::string& bindIp, int depth) {
    std::vector<std::wstring> ips;
    if (depth > 2 || host.empty()) return ips;
    std::string ascii = Utf8FromWide(host);
    for (uint16_t type : {static_cast<uint16_t>(1), static_cast<uint16_t>(28)}) {
        std::vector<unsigned char> query = BuildQuery(ascii, type);
        if (query.empty()) continue;
        for (const auto& server : upstream) {
            std::vector<unsigned char> reply = Exchange(server, bindIp, query);
            if (reply.empty()) continue;
            Parsed parsed = ParseRecords(reply.data(), reply.size());
            ips.insert(ips.end(), parsed.ips.begin(), parsed.ips.end());
            if (ips.empty() && !parsed.cname.empty() && parsed.cname != ascii) {
                std::vector<std::wstring> followed = ResolveHost(WideFromUtf8(parsed.cname), upstream, bindIp, depth + 1);
                ips.insert(ips.end(), followed.begin(), followed.end());
            }
            break;
        }
    }
    std::sort(ips.begin(), ips.end());
    ips.erase(std::unique(ips.begin(), ips.end()), ips.end());
    return ips;
}

bool WaitApplied() {
    unsigned want = g_ipGen.load();
    if (g_syncCovered.load() >= want) return true;
    g_waiting.fetch_add(1);
    HWND hwnd = reinterpret_cast<HWND>(g_hwnd.load());
    if (hwnd && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_DOMAIN, 0, 0);
    bool ok = false;
    for (int i = 0; i < 30 && !g_stop.load(); ++i) {
        if (g_syncCovered.load() >= want) { ok = true; break; }
        if (g_appliedEvent) {
            ResetEvent(g_appliedEvent);
            if (g_syncCovered.load() >= want) { ok = true; break; }
            WaitForSingleObject(g_appliedEvent, 100);
        } else {
            Sleep(100);
        }
    }
    if (!ok) ok = g_syncCovered.load() >= want;
    g_waiting.fetch_sub(1);
    return ok;
}

std::wstring QueryName(const unsigned char* packet, size_t size) {
    if (size < 12) return L"";
    size_t offset = 12;
    std::string name;
    if (!ReadName(packet, size, offset, name)) return L"";
    std::wstring wide = Lower(WideFromUtf8(name));
    while (!wide.empty() && wide.back() == L'.') wide.pop_back();
    return wide;
}

std::vector<unsigned char> ReplyCode(const std::vector<unsigned char>& query, uint16_t rcode) {
    if (query.size() < 12) return {};
    std::vector<unsigned char> out = query;
    uint16_t flags = Read16(out.data() + 2);
    flags = static_cast<uint16_t>((flags & 0x0110) | 0x8000 | 0x0080 | (rcode & 0x000F));
    out[2] = static_cast<unsigned char>(flags >> 8);
    out[3] = static_cast<unsigned char>(flags & 0xFF);
    out[6] = out[7] = 0;
    out[8] = out[9] = 0;
    out[10] = out[11] = 0;
    size_t offset = 12;
    std::string name;
    if (!ReadName(out.data(), out.size(), offset, name) || offset + 4 > out.size()) return {};
    out.resize(offset + 4);
    return out;
}

const Watch* BestWatch(const std::vector<Watch>& rows, const std::wstring& query, Watch& storage) {
    const Watch* best = nullptr;
    size_t length = 0;
    for (const auto& row : rows) {
        if (!DomainCovers(query, row.name)) continue;
        if (!best || row.name.size() >= length) {
            storage = row;
            best = &storage;
            length = row.name.size();
        }
    }
    return best;
}

std::vector<Watch> CopyWatch() {
    std::lock_guard<std::mutex> lock(g_watchMu);
    return g_watch;
}

bool AdapterUp(const std::wstring& adapter) {
    try {
        return TrafficFor(LiveAdapters(), adapter).ready;
    } catch (...) {
        return false;
    }
}

std::vector<unsigned char> AnswerQuery(const std::vector<unsigned char>& query) {
    std::wstring name = QueryName(query.data(), query.size());
    if (name.empty()) return ReplyCode(query, 1);
    std::vector<Watch> rows = CopyWatch();
    Watch matched;
    const Watch* watch = BestWatch(rows, name, matched);
    if (!watch) {
        Nic any = FindNic(L"");
        std::vector<std::string> servers = Upstreams(any, false);
        if (servers.empty()) return ReplyCode(query, 2);
        std::vector<unsigned char> relay = Exchange(servers[0], "", query);
        if (relay.empty()) return ReplyCode(query, 2);
        return relay;
    }
    if (!AdapterUp(watch->adapter)) return ReplyCode(query, 3);
    Nic nic = FindNic(watch->adapter);
    std::string bindIp = nic.hasV4 ? Utf8FromWide(TextV4(nic.v4)) : "";
    std::vector<std::string> servers = Upstreams(nic, nic.up);
    std::vector<unsigned char> relay;
    for (const auto& server : servers) {
        relay = Exchange(server, bindIp, query);
        if (!relay.empty()) break;
    }
    if (relay.empty()) return ReplyCode(query, 2);
    Parsed parsed = ParseRecords(relay.data(), relay.size());
    if (Remember(watch->id, name, parsed.ips)) {
        if (!WaitApplied()) return ReplyCode(query, 2);
    } else if (!name.empty()) {
        Remember(watch->id, name, {});
    }
    return relay;
}

void HandleUdp(SOCKET sock) {
    unsigned char buf[2048];
    sockaddr_in from{};
    int fromLen = sizeof(from);
    int got = recvfrom(sock, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
    if (got < 12) return;
    std::vector<unsigned char> query(buf, buf + got);
    std::vector<unsigned char> reply = AnswerQuery(query);
    if (!reply.empty()) sendto(sock, reinterpret_cast<const char*>(reply.data()), static_cast<int>(reply.size()), 0, reinterpret_cast<sockaddr*>(&from), fromLen);
}

bool ReadSocket(SOCKET sock, char* data, int need) {
    int got = 0;
    while (got < need) {
        int n = recv(sock, data + got, need - got, 0);
        if (n <= 0) return false;
        got += n;
    }
    return true;
}

void HandleTcp(SOCKET listenSock) {
    sockaddr_in from{};
    int fromLen = sizeof(from);
    SOCKET client = accept(listenSock, reinterpret_cast<sockaddr*>(&from), &fromLen);
    if (client == INVALID_SOCKET) return;
    DWORD timeout = 1500;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    unsigned char head[2]{};
    std::vector<unsigned char> reply;
    if (ReadSocket(client, reinterpret_cast<char*>(head), 2)) {
        int need = (head[0] << 8) | head[1];
        if (need >= 12 && need <= 4096) {
            std::vector<unsigned char> query(static_cast<size_t>(need));
            if (ReadSocket(client, reinterpret_cast<char*>(query.data()), need)) reply = AnswerQuery(query);
        }
    }
    if (reply.size() >= 12 && reply.size() <= 65535) {
        unsigned char prefix[2] = {static_cast<unsigned char>(reply.size() >> 8), static_cast<unsigned char>(reply.size() & 0xFF)};
        send(client, reinterpret_cast<const char*>(prefix), 2, 0);
        send(client, reinterpret_cast<const char*>(reply.data()), static_cast<int>(reply.size()), 0);
    }
    closesocket(client);
}

SOCKET BindUdp() {
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) return INVALID_SOCKET;
    BOOL yes = TRUE;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port = htons(53);
    if (bind(sock, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        closesocket(sock);
        return INVALID_SOCKET;
    }
    return sock;
}

SOCKET BindTcp() {
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) return INVALID_SOCKET;
    BOOL yes = TRUE;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port = htons(53);
    if (bind(sock, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0 || listen(sock, 8) != 0) {
        closesocket(sock);
        return INVALID_SOCKET;
    }
    u_long nb = 1;
    ioctlsocket(sock, FIONBIO, &nb);
    return sock;
}

void ResolveWatch() {
    std::vector<Watch> rows = CopyWatch();
    bool changed = false;
    for (const auto& row : rows) {
        if (g_stop.load()) return;
        if (IsIpv4Text(row.name) || IsIpv6Text(row.name)) continue;
        Nic nic = FindNic(row.adapter);
        bool up = false;
        try { up = TrafficFor(LiveAdapters(), row.adapter).ready; } catch (...) { up = false; }
        std::string bindIp = (up && nic.hasV4) ? Utf8FromWide(TextV4(nic.v4)) : "";
        std::vector<std::string> servers = Upstreams(nic, up && nic.up);
        for (const auto& name : NamesFor(row.id, row.name)) {
            if (g_stop.load()) return;
            std::vector<std::wstring> ips = ResolveHost(name, servers, bindIp, 0);
            if (Remember(row.id, name, ips)) changed = true;
        }
    }
    if (changed) WaitApplied();
}

void MonitorMain() {
    g_workerId = GetCurrentThreadId();
    g_running = true;
    EnsureWinsock();
    SOCKET udp = BindUdp();
    SOCKET tcp = BindTcp();
    g_dnsUp = udp != INVALID_SOCKET;
    if (udp == INVALID_SOCKET) Log(L"domain dns socket was not bound");
    ULONGLONG next = 0;
    unsigned seen = 0;
    while (!g_stop.load()) {
        unsigned gen = g_watchGen.load();
        ULONGLONG now = GetTickCount64();
        if (gen != seen || now >= next) {
            seen = gen;
            try { ResolveWatch(); } catch (...) {}
            next = GetTickCount64() + 20000;
        }
        if (udp == INVALID_SOCKET) udp = BindUdp();
        if (tcp == INVALID_SOCKET) tcp = BindTcp();
        g_dnsUp = udp != INVALID_SOCKET;
        fd_set read;
        FD_ZERO(&read);
        SOCKET top = 0;
        if (udp != INVALID_SOCKET) { FD_SET(udp, &read); if (udp > top) top = udp; }
        if (tcp != INVALID_SOCKET) { FD_SET(tcp, &read); if (tcp > top) top = tcp; }
        timeval wait{};
        wait.tv_sec = 0;
        wait.tv_usec = 400000;
        int ready = (udp == INVALID_SOCKET && tcp == INVALID_SOCKET) ? 0 : select(static_cast<int>(top + 1), &read, nullptr, nullptr, &wait);
        if (ready > 0 && udp != INVALID_SOCKET && FD_ISSET(udp, &read)) HandleUdp(udp);
        if (ready > 0 && tcp != INVALID_SOCKET && FD_ISSET(tcp, &read)) HandleTcp(tcp);
    }
    if (udp != INVALID_SOCKET) closesocket(udp);
    if (tcp != INVALID_SOCKET) closesocket(tcp);
    g_dnsUp = false;
    g_running = false;
}

DWORD WINAPI DomainThreadProc(LPVOID) {
    try {
        MonitorMain();
    } catch (...) {
        Log(L"domain monitor stopped");
        g_running = false;
        g_dnsUp = false;
    }
    return 0;
}

void DeleteNrptKeys() {
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kNrpt, 0, KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | KEY_SET_VALUE, &root) != ERROR_SUCCESS) return;
    std::vector<std::wstring> doomed;
    DWORD index = 0;
    wchar_t name[128];
    while (true) {
        DWORD len = 128;
        LONG result = RegEnumKeyExW(root, index, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (result != ERROR_SUCCESS) break;
        HKEY child = nullptr;
        if (RegOpenKeyExW(root, name, 0, KEY_QUERY_VALUE, &child) == ERROR_SUCCESS) {
            wchar_t comment[128]{};
            DWORD bytes = sizeof(comment);
            DWORD kind = 0;
            if (RegQueryValueExW(child, L"Comment", nullptr, &kind, reinterpret_cast<BYTE*>(comment), &bytes) == ERROR_SUCCESS && kind == REG_SZ && bytes >= sizeof(wchar_t)) {
                size_t chars = bytes / sizeof(wchar_t);
                if (chars > 128) chars = 128;
                comment[chars - 1] = 0;
                if (wcscmp(comment, kMark) == 0) doomed.emplace_back(name);
            }
            RegCloseKey(child);
        }
        ++index;
    }
    for (const auto& key : doomed) RegDeleteKeyW(root, key.c_str());
    RegCloseKey(root);
}

void WriteNrpt(const std::wstring& domain) {
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) return;
    wchar_t text[64];
    swprintf_s(text, L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
        id.Data1, id.Data2, id.Data3,
        id.Data4[0], id.Data4[1], id.Data4[2], id.Data4[3],
        id.Data4[4], id.Data4[5], id.Data4[6], id.Data4[7]);
    std::wstring path = std::wstring(kNrpt) + L"\\" + text;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    std::wstring ns = domain.empty() || domain.front() == L'.' ? domain : L"." + domain;
    DWORD options = 8;
    DWORD version = 2;
    RegSetValueExW(key, L"Name", 0, REG_SZ, reinterpret_cast<const BYTE*>(ns.c_str()), static_cast<DWORD>((ns.size() + 1) * sizeof(wchar_t)));
    const wchar_t* server = L"127.0.0.1";
    RegSetValueExW(key, L"GenericDNSServers", 0, REG_SZ, reinterpret_cast<const BYTE*>(server), static_cast<DWORD>((wcslen(server) + 1) * sizeof(wchar_t)));
    RegSetValueExW(key, L"Comment", 0, REG_SZ, reinterpret_cast<const BYTE*>(kMark), static_cast<DWORD>((wcslen(kMark) + 1) * sizeof(wchar_t)));
    RegSetValueExW(key, L"DisplayName", 0, REG_SZ, reinterpret_cast<const BYTE*>(kMark), static_cast<DWORD>((wcslen(kMark) + 1) * sizeof(wchar_t)));
    RegSetValueExW(key, L"ConfigOptions", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&options), sizeof(options));
    RegSetValueExW(key, L"Version", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&version), sizeof(version));
    RegCloseKey(key);
}

std::vector<SavedRoute> ReadRoutes() {
    std::vector<SavedRoute> rows;
    HANDLE file = CreateFileW(RoutePath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return rows;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 1024 * 1024) {
        CloseHandle(file);
        return rows;
    }
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr);
    CloseHandle(file);
    bytes.resize(got);
    std::wstring text = WideFromUtf8(bytes);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find_first_of(L"\r\n", at);
        std::wstring line = Trim(text.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at));
        if (end == std::wstring::npos) at = text.size();
        else {
            at = end + 1;
            if (at < text.size() && text[end] == L'\r' && text[at] == L'\n') ++at;
        }
        std::vector<std::wstring> parts = Split(line, L' ');
        if (parts.size() != 4) continue;
        SavedRoute row;
        row.family = parts[0] == L"6" ? 6 : 4;
        row.dest = parts[1];
        row.hop = parts[2];
        row.luid = _wcstoui64(parts[3].c_str(), nullptr, 10);
        if (!row.dest.empty() && row.luid) rows.push_back(row);
    }
    return rows;
}

void WriteRoutes(const std::vector<SavedRoute>& rows) {
    CreateDirectoryW(g_paths.root.c_str(), nullptr);
    if (rows.empty()) {
        DeleteFileW(RoutePath().c_str());
        return;
    }
    HANDLE file = CreateFileW(RoutePath().c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    std::wstring text;
    for (const auto& row : rows) {
        text += (row.family == 6 ? L"6 " : L"4 ");
        text += row.dest + L" " + (row.hop.empty() ? L"-" : row.hop) + L" " + std::to_wstring(row.luid) + L"\r\n";
    }
    std::string utf8 = Utf8FromWide(text);
    DWORD wrote = 0;
    if (!utf8.empty()) WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
    CloseHandle(file);
}

bool SameRoute(const SavedRoute& a, const SavedRoute& b) {
    return a.family == b.family && IeEquals(a.dest, b.dest) && a.luid == b.luid && IeEquals(a.hop, b.hop);
}

struct RouteBox {
    MIB_IPFORWARD_ROW2 row;
    unsigned char pad[256];
};

void FillRoute(MIB_IPFORWARD_ROW2& row, const SavedRoute& saved) {
    InitializeIpForwardEntry(&row);
    row.InterfaceLuid.Value = saved.luid;
    row.Metric = 5;
    row.Protocol = static_cast<NL_ROUTE_PROTOCOL>(MIB_IPPROTO_NETMGMT);
    if (saved.family == 6) {
        row.DestinationPrefix.Prefix.si_family = AF_INET6;
        row.DestinationPrefix.Prefix.Ipv6.sin6_family = AF_INET6;
        inet_pton(AF_INET6, Utf8FromWide(saved.dest).c_str(), &row.DestinationPrefix.Prefix.Ipv6.sin6_addr);
        row.DestinationPrefix.PrefixLength = 128;
        row.NextHop.si_family = AF_INET6;
        row.NextHop.Ipv6.sin6_family = AF_INET6;
        if (!saved.hop.empty() && saved.hop != L"-") inet_pton(AF_INET6, Utf8FromWide(saved.hop).c_str(), &row.NextHop.Ipv6.sin6_addr);
    } else {
        row.DestinationPrefix.Prefix.si_family = AF_INET;
        row.DestinationPrefix.Prefix.Ipv4.sin_family = AF_INET;
        inet_pton(AF_INET, Utf8FromWide(saved.dest).c_str(), &row.DestinationPrefix.Prefix.Ipv4.sin_addr);
        row.DestinationPrefix.PrefixLength = 32;
        row.NextHop.si_family = AF_INET;
        row.NextHop.Ipv4.sin_family = AF_INET;
        if (!saved.hop.empty() && saved.hop != L"-") inet_pton(AF_INET, Utf8FromWide(saved.hop).c_str(), &row.NextHop.Ipv4.sin_addr);
    }
}

void DeleteRoute(const SavedRoute& saved) {
    RouteBox box{};
    FillRoute(box.row, saved);
    DWORD result = DeleteIpForwardEntry2(&box.row);
    if (result != NO_ERROR && result != ERROR_NOT_FOUND) Log(L"domain route remove " + saved.dest + L" " + std::to_wstring(result));
}

void AddRoute(const SavedRoute& saved) {
    RouteBox box{};
    FillRoute(box.row, saved);
    DWORD result = CreateIpForwardEntry2(&box.row);
    if (result != NO_ERROR && result != ERROR_OBJECT_ALREADY_EXISTS) Log(L"domain route add " + saved.dest + L" " + std::to_wstring(result));
}

bool UsableV4(const IN_ADDR& addr) {
    unsigned long ip = ntohl(addr.s_addr);
    if (ip == 0 || ip == 0xFFFFFFFF) return false;
    if ((ip >> 24) == 127) return false;
    if ((ip & 0xF0000000) == 0xE0000000) return false;
    return true;
}

std::wstring CanonicalIp(const std::wstring& text) {
    std::wstring name = Trim(text);
    if (name.empty()) return L"";
    for (auto& ch : name) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    if (name.front() == L'[') {
        size_t end = name.find(L']');
        if (end == std::wstring::npos) return L"";
        name = name.substr(1, end - 1);
    }
    IN_ADDR v4{};
    if (inet_pton(AF_INET, Utf8FromWide(name).c_str(), &v4) == 1) {
        if (!UsableV4(v4)) return L"";
        return TextV4(v4);
    }
    IN6_ADDR v6{};
    if (inet_pton(AF_INET6, Utf8FromWide(name).c_str(), &v6) == 1) {
        if (!PublicV6(v6)) return L"";
        return TextV6(v6);
    }
    return L"";
}

std::vector<std::wstring> AddressesOf(const std::wstring& name, const std::wstring& id) {
    if (IsIpv4Text(name) || IsIpv6Text(name)) return {name};
    return IpsFor(id);
}

}  // namespace

std::wstring NormalizeDomain(const std::wstring& text) {
    EnsureWinsock();
    std::wstring name = Trim(text);
    if (name.empty()) return L"";
    std::wstring address = CanonicalIp(name);
    if (!address.empty()) return address;
    for (auto& ch : name) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    size_t scheme = name.find(L"://");
    if (scheme != std::wstring::npos) name = name.substr(scheme + 3);
    size_t slash = name.find_first_of(L"/?#");
    if (slash != std::wstring::npos) name = name.substr(0, slash);
    size_t at = name.find(L'@');
    if (at != std::wstring::npos) name = name.substr(at + 1);
    if (!name.empty() && name.front() == L'[') return L"";
    size_t colon = name.rfind(L':');
    if (colon != std::wstring::npos && name.find(L':') == colon) {
        bool port = !name.substr(colon + 1).empty();
        for (wchar_t ch : name.substr(colon + 1)) if (ch < L'0' || ch > L'9') port = false;
        if (port) name = name.substr(0, colon);
    }
    while (!name.empty() && name.back() == L'.') name.pop_back();
    if (name.rfind(L"*.", 0) == 0) name = name.substr(2);
    name = ToAscii(name);
    if (name.empty()) return L"";
    for (auto& ch : name) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    address = CanonicalIp(name);
    if (!address.empty()) return address;
    if (name.size() > 253 || name.find(L'.') == std::wstring::npos) return L"";
    size_t atLabel = 0;
    int labels = 0;
    while (atLabel <= name.size()) {
        size_t dot = name.find(L'.', atLabel);
        if (dot == std::wstring::npos) dot = name.size();
        if (!GoodLabel(name.substr(atLabel, dot - atLabel))) return L"";
        ++labels;
        if (dot == name.size()) break;
        atLabel = dot + 1;
    }
    if (labels < 2) return L"";
    return name;
}

bool DomainCovers(const std::wstring& queryName, const std::wstring& ruleName) {
    if (queryName.empty() || ruleName.empty()) return false;
    if (IeEquals(queryName, ruleName)) return true;
    if (queryName.size() <= ruleName.size()) return false;
    if (queryName[queryName.size() - ruleName.size() - 1] != L'.') return false;
    return IeEquals(queryName.substr(queryName.size() - ruleName.size()), ruleName);
}

std::wstring DomainStateKey(const std::vector<Adapter>& rows) {
    if (!g_config.domainsEnabled) return L"off";
    std::vector<std::wstring> parts;
    for (const auto& domain : g_config.domains) {
        if (!domain.enabled || domain.name.empty()) continue;
        Traffic traffic = TrafficFor(rows, domain.adapter);
        std::vector<std::wstring> ips = AddressesOf(domain.name, domain.id);
        std::sort(ips.begin(), ips.end());
        std::vector<std::wstring> blocked;
        for (const auto& name : traffic.blocked) if (!name.empty()) blocked.push_back(Lower(name));
        std::sort(blocked.begin(), blocked.end());
        parts.push_back(Lower(domain.name) + L"|" + Lower(domain.adapter) + L"|" + (traffic.ready ? L"1" : L"0") + L"|" + Join(ips, L",") + L"|" + Join(blocked, L","));
    }
    std::sort(parts.begin(), parts.end());
    return Join(parts, L";");
}

std::vector<DomainBlock> CollectDomainBlocks(const std::vector<Adapter>& rows) {
    std::vector<DomainBlock> blocks;
    if (!g_config.domainsEnabled) return blocks;
    for (const auto& domain : g_config.domains) {
        if (!domain.enabled || domain.name.empty()) continue;
        Traffic traffic = TrafficFor(rows, domain.adapter);
        DomainBlock block;
        block.id = domain.id;
        block.name = domain.name;
        block.adapter = domain.adapter;
        block.ready = traffic.ready;
        block.blocked = traffic.blocked;
        block.allowed = traffic.allowed;
        block.addresses = AddressesOf(domain.name, domain.id);
        std::sort(block.addresses.begin(), block.addresses.end());
        blocks.push_back(std::move(block));
    }
    return blocks;
}

std::wstring DomainSummary(const std::vector<Adapter>& rows) {
    std::vector<DomainBlock> blocks = CollectDomainBlocks(rows);
    if (!g_config.domainsEnabled) return L"";
    if (blocks.empty()) return T(L"domainNone");
    int open = 0;
    int closed = 0;
    for (const auto& block : blocks) {
        if (block.ready) ++open;
        else ++closed;
    }
    std::wstring text;
    if (closed == 0) text = Format(T(L"domainAllOpen"), std::to_wstring(open));
    else if (open == 0) text = Format(T(L"domainAllClosed"), std::to_wstring(closed));
    else text = Format(T(L"domainMix"), std::to_wstring(open), std::to_wstring(closed));
    if (!DomainDnsListening()) text += L" " + T(L"domainDnsDown");
    return text;
}

bool DomainAttention(const std::vector<Adapter>& rows) {
    if (!g_config.domainsEnabled) return false;
    for (const auto& block : CollectDomainBlocks(rows)) {
        if (!block.ready) return true;
    }
    return false;
}

bool DomainDnsListening() { return g_dnsUp.load(); }

void PublishDomainWatch() {
    std::vector<Watch> rows;
    std::vector<std::wstring> keep;
    for (const auto& domain : g_config.domains) {
        if (!domain.id.empty()) keep.push_back(domain.id);
        if (!g_config.domainsEnabled || !domain.enabled || domain.name.empty()) continue;
        rows.push_back({domain.id, domain.name, domain.adapter});
    }
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(g_watchMu);
        if (g_watch.size() != rows.size()) changed = true;
        else {
            for (size_t i = 0; i < rows.size(); ++i) {
                if (g_watch[i].id != rows[i].id || g_watch[i].name != rows[i].name || g_watch[i].adapter != rows[i].adapter) changed = true;
            }
        }
        g_watch = std::move(rows);
    }
    {
        std::lock_guard<std::mutex> lock(g_cacheMu);
        std::vector<Bag> remain;
        for (const auto& bag : g_bags) {
            bool used = false;
            for (const auto& id : keep) if (id == bag.id) used = true;
            if (used) remain.push_back(bag);
        }
        g_bags.swap(remain);
    }
    if (changed) g_watchGen.fetch_add(1);
}

void SetDomainSyncWindow(HWND hwnd) { g_hwnd.store(reinterpret_cast<uintptr_t>(hwnd)); }
void SetWorkerSync(bool on) { g_workerSync = on; }
bool WorkerSyncing() { return g_workerSync; }

void MarkDomainSync() { g_syncSeen.store(g_ipGen.load()); }

void NoteDomainApplied() {
    unsigned seen = g_syncSeen.load();
    unsigned covered = g_syncCovered.load();
    if (seen > covered) g_syncCovered.store(seen);
    if (g_appliedEvent) SetEvent(g_appliedEvent);
}

void StartDomainMonitor() {
    EnsureWinsock();
    if (!g_appliedEvent) g_appliedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_running.load() || g_waiting.load() > 0) {
        g_stop = false;
        return;
    }
    if (g_thread) {
        if (WaitForSingleObject(g_thread, 0) == WAIT_TIMEOUT) {
            g_stop = false;
            return;
        }
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    LoadCache();
    g_stop = false;
    g_thread = CreateThread(nullptr, 0, DomainThreadProc, nullptr, 0, nullptr);
}

void SignalStopDomainMonitor() { g_stop = true; }

void JoinDomainMonitor() {
    if (!g_stop.load()) return;
    if (g_waiting.load() > 0 || WorkerSyncing()) return;
    if (!g_thread || GetCurrentThreadId() == g_workerId) return;
    while (WaitForSingleObject(g_thread, 200) == WAIT_TIMEOUT) NoteWork(T(L"workWait"));
    CloseHandle(g_thread);
    g_thread = nullptr;
}

void ShutdownDomainMonitor() {
    SetDomainSyncWindow(nullptr);
    SignalStopDomainMonitor();
    for (int i = 0; i < 50; ++i) {
        JoinDomainMonitor();
        if (!g_thread) return;
        Sleep(100);
    }
}

void LoadDomainCache() {
    EnsureWinsock();
    LoadCache();
}

void ShutdownWinsock() {
    if (!g_wsa) return;
    g_wsa = false;
    WSACleanup();
}

void RequestDomainSync() {
    HWND hwnd = reinterpret_cast<HWND>(g_hwnd.load());
    if (hwnd && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_DOMAIN, 0, 0);
}

void ApplyDomainNames(const std::vector<std::wstring>& names) {
    std::vector<std::wstring> wanted;
    for (const auto& name : names) {
        if (name.empty() || IsIpv4Text(name) || IsIpv6Text(name)) continue;
        bool seen = false;
        for (const auto& have : wanted) if (IeEquals(have, name)) seen = true;
        if (!seen) wanted.push_back(Lower(name));
    }
    std::sort(wanted.begin(), wanted.end());
    if (wanted == g_nrptApplied) return;
    NoteWork(T(L"workDns"));
    DeleteNrptKeys();
    for (const auto& name : wanted) WriteNrpt(name);
    g_nrptApplied = wanted;
    FlushResolver();
    Log(L"domain dns names=" + std::to_wstring(wanted.size()));
}

void ApplyDomainRoutes(const std::vector<DomainBlock>& blocks) {
    NoteWork(T(L"workRoutes"));
    std::vector<SavedRoute> desired;
    for (const auto& block : blocks) {
        if (!block.ready || block.addresses.empty()) continue;
        Nic nic = FindNic(block.adapter);
        if (!nic.found || nic.luid.Value == 0) continue;
        std::wstring hop4 = nic.hasGw4 ? TextV4(nic.gw4) : L"";
        if (hop4.empty()) hop4 = GatewayFor(nic.luid, AF_INET);
        std::wstring hop6 = nic.hasGw6 ? TextV6(nic.gw6) : L"";
        if (hop6.empty()) hop6 = GatewayFor(nic.luid, AF_INET6);
        size_t before = desired.size();
        Log(L"domain gateway " + block.adapter + L" v4=" + (hop4.empty() ? L"-" : hop4) + L" v6=" + (hop6.empty() ? L"-" : hop6));
        for (const auto& address : block.addresses) {
            SavedRoute row;
            row.luid = nic.luid.Value;
            row.dest = address;
            if (IsIpv4Text(address)) {
                row.family = 4;
                if (OnLink4(nic, address)) row.hop = L"-";
                else if (hop4.empty()) continue;
                else row.hop = hop4;
            } else if (IsIpv6Text(address)) {
                if (hop6.empty()) continue;
                row.family = 6;
                row.hop = hop6;
            } else continue;
            bool seen = false;
            for (const auto& have : desired) if (SameRoute(have, row)) seen = true;
            if (!seen) desired.push_back(row);
        }
        if (desired.size() == before) Log(L"domain gateway " + block.adapter + L" missing");
    }
    std::vector<SavedRoute> previous = ReadRoutes();
    for (const auto& old : previous) {
        bool keep = false;
        for (const auto& row : desired) if (SameRoute(old, row)) keep = true;
        if (!keep) DeleteRoute(old);
    }
    for (const auto& row : desired) {
        bool have = false;
        for (const auto& old : previous) if (SameRoute(old, row)) have = true;
        if (!have) AddRoute(row);
    }
    WriteRoutes(desired);
}

void ClearDomainNetwork() {
    DeleteNrptKeys();
    g_nrptApplied.clear();
    for (const auto& row : ReadRoutes()) DeleteRoute(row);
    DeleteFileW(RoutePath().c_str());
    FlushResolver();
}
