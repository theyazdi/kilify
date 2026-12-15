#include "ks.h"

#include <algorithm>
#include <mutex>

void Log(const std::wstring& message) {
    try {
        static std::mutex gate;
        std::lock_guard<std::mutex> lock(gate);
        CreateDirectoryW(g_paths.root.c_str(), nullptr);
        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t stamp[40];
        swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u  ",
            now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        std::wstring line = stamp + message + L"\r\n";
        HANDLE file = CreateFileW(g_paths.log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        if (GetFileSize(file, nullptr) == 0) {
            const unsigned char bom[] = {0xEF, 0xBB, 0xBF};
            DWORD wrote = 0;
            WriteFile(file, bom, 3, &wrote, nullptr);
        }
        std::string utf8 = Utf8FromWide(line);
        DWORD wrote = 0;
        WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
        CloseHandle(file);
    } catch (...) {
    }
}

void SetPaths(const std::wstring& root) {
    g_paths.root = root;
    g_paths.config = root + L"\\config.json";
    g_paths.log = root + L"\\killswitch.log";
    g_paths.armed = root + L"\\armed.flag";
}

void InitPaths() {
    wchar_t appdata[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (!n || n >= MAX_PATH) SetPaths(ExeDir());
    else SetPaths(std::wstring(appdata) + L"\\KillSwitch");
}

Config DefaultConfig() {
    return Config{};
}

namespace {

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    std::wstring str;
    std::vector<Json> arr;
    std::vector<std::pair<std::wstring, Json>> obj;

    const Json* get(const wchar_t* key) const {
        for (const auto& item : obj) {
            if (item.first == key) return &item.second;
        }
        return nullptr;
    }
};

class Parser {
public:
    explicit Parser(const std::wstring& text) : s(text.c_str()) {}
    Json Parse() {
        Json value = ParseValue();
        Skip();
        if (*s) throw KsError(L"config.json is not valid");
        return value;
    }

private:
    const wchar_t* s;
    void Skip() {
        while (*s == L' ' || *s == L'\t' || *s == L'\r' || *s == L'\n') ++s;
    }
    [[noreturn]] void Bad() { throw KsError(L"config.json is not valid"); }
    Json ParseValue() {
        Skip();
        if (*s == L'{') return ParseObject();
        if (*s == L'[') return ParseArray();
        if (*s == L'"') {
            Json value;
            value.type = Json::String;
            value.str = ParseString();
            return value;
        }
        if (wcsncmp(s, L"true", 4) == 0) { s += 4; Json v; v.type = Json::Bool; v.b = true; return v; }
        if (wcsncmp(s, L"false", 5) == 0) { s += 5; Json v; v.type = Json::Bool; v.b = false; return v; }
        if (wcsncmp(s, L"null", 4) == 0) { s += 4; return Json{}; }
        if (*s == L'-' || (*s >= L'0' && *s <= L'9')) {
            if (*s == L'-') ++s;
            while (*s >= L'0' && *s <= L'9') ++s;
            if (*s == L'.') { ++s; while (*s >= L'0' && *s <= L'9') ++s; }
            if (*s == L'e' || *s == L'E') {
                ++s;
                if (*s == L'+' || *s == L'-') ++s;
                while (*s >= L'0' && *s <= L'9') ++s;
            }
            Json v;
            v.type = Json::Number;
            return v;
        }
        Bad();
    }
    std::wstring ParseString() {
        if (*s != L'"') Bad();
        ++s;
        std::wstring out;
        while (*s && *s != L'"') {
            if (*s == L'\\') {
                ++s;
                if (!*s) Bad();
                switch (*s) {
                case L'"':
                case L'\\':
                case L'/': out.push_back(*s); break;
                case L'b': out.push_back(L'\b'); break;
                case L'f': out.push_back(L'\f'); break;
                case L'n': out.push_back(L'\n'); break;
                case L'r': out.push_back(L'\r'); break;
                case L't': out.push_back(L'\t'); break;
                case L'u': {
                    unsigned code = 0;
                    for (int i = 0; i < 4; ++i) {
                        ++s;
                        wchar_t c = *s;
                        code <<= 4;
                        if (c >= L'0' && c <= L'9') code += c - L'0';
                        else if (c >= L'a' && c <= L'f') code += c - L'a' + 10;
                        else if (c >= L'A' && c <= L'F') code += c - L'A' + 10;
                        else Bad();
                    }
                    out.push_back(static_cast<wchar_t>(code));
                    break;
                }
                default: Bad();
                }
                ++s;
            } else {
                out.push_back(*s);
                ++s;
            }
        }
        if (*s != L'"') Bad();
        ++s;
        return out;
    }
    Json ParseObject() {
        if (*s != L'{') Bad();
        ++s;
        Json value;
        value.type = Json::Object;
        Skip();
        if (*s == L'}') { ++s; return value; }
        while (*s) {
            Skip();
            std::wstring key = ParseString();
            Skip();
            if (*s != L':') Bad();
            ++s;
            value.obj.emplace_back(key, ParseValue());
            Skip();
            if (*s == L',') { ++s; continue; }
            if (*s == L'}') { ++s; return value; }
            Bad();
        }
        Bad();
    }
    Json ParseArray() {
        if (*s != L'[') Bad();
        ++s;
        Json value;
        value.type = Json::Array;
        Skip();
        if (*s == L']') { ++s; return value; }
        while (*s) {
            value.arr.push_back(ParseValue());
            Skip();
            if (*s == L',') { ++s; continue; }
            if (*s == L']') { ++s; return value; }
            Bad();
        }
        Bad();
    }
};

std::wstring ReadFileText(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw KsError(L"config.json could not be read");
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(file);
        throw KsError(L"config.json could not be read");
    }
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    if (!bytes.empty() && !ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr)) {
        CloseHandle(file);
        throw KsError(L"config.json could not be read");
    }
    CloseHandle(file);
    bytes.resize(got);
    size_t offset = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        offset = 3;
    }
    return WideFromUtf8(bytes.substr(offset));
}

void WriteFileText(const std::wstring& path, const std::wstring& text) {
    CreateDirectoryW(g_paths.root.c_str(), nullptr);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw KsError(L"config.json could not be saved");
    const unsigned char bom[] = {0xEF, 0xBB, 0xBF};
    DWORD wrote = 0;
    WriteFile(file, bom, 3, &wrote, nullptr);
    std::string utf8 = Utf8FromWide(text);
    if (!utf8.empty()) WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
    CloseHandle(file);
}

std::wstring EscapeJson(const std::wstring& value) {
    std::wstring out;
    out.reserve(value.size() + 8);
    for (wchar_t ch : value) {
        switch (ch) {
        case L'\\': out += L"\\\\"; break;
        case L'"': out += L"\\\""; break;
        case L'\r': out += L"\\r"; break;
        case L'\n': out += L"\\n"; break;
        case L'\t': out += L"\\t"; break;
        default: out.push_back(ch); break;
        }
    }
    return out;
}

bool AsBool(const Json* value, bool fallback) {
    if (!value) return fallback;
    if (value->type == Json::Bool) return value->b;
    if (value->type == Json::String) return IeEquals(value->str, L"true");
    return fallback;
}

std::wstring AsString(const Json* value) {
    if (!value || value->type != Json::String) return L"";
    return value->str;
}

ULONGLONG g_stamp = 0;
bool g_missing = true;
bool g_haveStamp = false;

}  // namespace

Config ReadConfig() {
    if (!FileExists(g_paths.config)) return DefaultConfig();
    Json root = Parser(ReadFileText(g_paths.config)).Parse();
    if (root.type != Json::Object) throw KsError(L"config.json is not valid");
    Config config = DefaultConfig();
    config.enabled = AsBool(root.get(L"enabled"), false);
    if (root.get(L"allowLan")) config.allowLan = AsBool(root.get(L"allowLan"), true);
    config.startWithWindows = AsBool(root.get(L"startWithWindows"), false);
    config.domainsEnabled = AsBool(root.get(L"domainsEnabled"), false);
    config.language = IeEquals(AsString(root.get(L"language")), L"en") ? L"en" : L"fa";
    std::wstring legacy;
    if (IeEquals(AsString(root.get(L"vpnMode")), L"manual")) legacy = AsString(root.get(L"vpnAdapterName"));
    const Json* apps = root.get(L"apps");
    if (apps && apps->type == Json::Array) {
        for (const Json& item : apps->arr) {
            if (item.type != Json::Object) continue;
            std::wstring path = AsString(item.get(L"path"));
            if (path.empty()) continue;
            AppEntry app;
            app.id = AsString(item.get(L"id"));
            if (app.id.empty()) app.id = NewId();
            app.name = AsString(item.get(L"name"));
            if (app.name.empty()) app.name = FileNameNoExt(path);
            app.path = path;
            app.adapter = AsString(item.get(L"adapter"));
            if (app.adapter.empty()) app.adapter = legacy;
            app.ruleName = AsString(item.get(L"ruleName"));
            config.apps.push_back(std::move(app));
        }
    }
    const Json* domains = root.get(L"domains");
    if (domains && domains->type == Json::Array) {
        for (const Json& item : domains->arr) {
            if (item.type != Json::Object) continue;
            std::wstring name = AsString(item.get(L"name"));
            if (name.empty()) continue;
            DomainEntry domain;
            domain.id = AsString(item.get(L"id"));
            if (domain.id.empty()) domain.id = NewId();
            domain.name = name;
            domain.adapter = AsString(item.get(L"adapter"));
            domain.enabled = AsBool(item.get(L"enabled"), true);
            domain.ruleName = AsString(item.get(L"ruleName"));
            config.domains.push_back(std::move(domain));
        }
    }
    const Json* clocks = root.get(L"clocks");
    if (clocks && clocks->type == Json::Array) {
        for (const Json& item : clocks->arr) {
            if (item.type != Json::Object) continue;
            std::wstring path = AsString(item.get(L"path"));
            if (path.empty()) continue;
            ClockEntry clock;
            clock.id = AsString(item.get(L"id"));
            if (clock.id.empty()) clock.id = NewId();
            clock.name = AsString(item.get(L"name"));
            if (clock.name.empty()) clock.name = FileNameNoExt(path);
            clock.path = path;
            clock.zone = AsString(item.get(L"zone"));
            config.clocks.push_back(std::move(clock));
        }
    }
    return config;
}

void SaveConfig(const Config& config) {
    std::wstring apps = L"[]";
    if (!config.apps.empty()) {
        std::wstring body;
        for (size_t i = 0; i < config.apps.size(); ++i) {
            const AppEntry& app = config.apps[i];
            if (i) body += L",\r\n";
            body += L"    {\r\n";
            body += L"      \"id\": \"" + EscapeJson(app.id) + L"\",\r\n";
            body += L"      \"name\": \"" + EscapeJson(app.name) + L"\",\r\n";
            body += L"      \"path\": \"" + EscapeJson(app.path) + L"\",\r\n";
            body += L"      \"adapter\": \"" + EscapeJson(app.adapter) + L"\",\r\n";
            body += L"      \"ruleName\": \"" + EscapeJson(app.ruleName) + L"\"\r\n";
            body += L"    }";
        }
        apps = L"[\r\n" + body + L"\r\n  ]";
    }
    std::wstring domains = L"[]";
    if (!config.domains.empty()) {
        std::wstring body;
        for (size_t i = 0; i < config.domains.size(); ++i) {
            const DomainEntry& domain = config.domains[i];
            if (i) body += L",\r\n";
            body += L"    {\r\n";
            body += L"      \"id\": \"" + EscapeJson(domain.id) + L"\",\r\n";
            body += L"      \"name\": \"" + EscapeJson(domain.name) + L"\",\r\n";
            body += L"      \"adapter\": \"" + EscapeJson(domain.adapter) + L"\",\r\n";
            body += std::wstring(L"      \"enabled\": ") + (domain.enabled ? L"true" : L"false") + L",\r\n";
            body += L"      \"ruleName\": \"" + EscapeJson(domain.ruleName) + L"\"\r\n";
            body += L"    }";
        }
        domains = L"[\r\n" + body + L"\r\n  ]";
    }
    std::wstring clocks = L"[]";
    if (!config.clocks.empty()) {
        std::wstring body;
        for (size_t i = 0; i < config.clocks.size(); ++i) {
            const ClockEntry& clock = config.clocks[i];
            if (i) body += L",\r\n";
            body += L"    {\r\n";
            body += L"      \"id\": \"" + EscapeJson(clock.id) + L"\",\r\n";
            body += L"      \"name\": \"" + EscapeJson(clock.name) + L"\",\r\n";
            body += L"      \"path\": \"" + EscapeJson(clock.path) + L"\",\r\n";
            body += L"      \"zone\": \"" + EscapeJson(clock.zone) + L"\"\r\n";
            body += L"    }";
        }
        clocks = L"[\r\n" + body + L"\r\n  ]";
    }
    std::wstring text;
    text += L"{\r\n";
    text += L"  \"version\": 4,\r\n";
    text += std::wstring(L"  \"enabled\": ") + (config.enabled ? L"true" : L"false") + L",\r\n";
    text += std::wstring(L"  \"allowLan\": ") + (config.allowLan ? L"true" : L"false") + L",\r\n";
    text += std::wstring(L"  \"startWithWindows\": ") + (config.startWithWindows ? L"true" : L"false") + L",\r\n";
    text += std::wstring(L"  \"domainsEnabled\": ") + (config.domainsEnabled ? L"true" : L"false") + L",\r\n";
    text += L"  \"language\": \"" + EscapeJson(config.language) + L"\",\r\n";
    text += L"  \"apps\": " + apps + L",\r\n";
    text += L"  \"domains\": " + domains + L",\r\n";
    text += L"  \"clocks\": " + clocks + L"\r\n";
    text += L"}\r\n";
    WriteFileText(g_paths.config, text);
    TouchStamp();
}

void SaveConfig() {
    SaveConfig(g_config);
}

void TouchStamp() {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(g_paths.config.c_str(), GetFileExInfoStandard, &data)) {
        g_missing = true;
        g_haveStamp = true;
        g_stamp = 0;
        return;
    }
    ULARGE_INTEGER time{};
    time.LowPart = data.ftLastWriteTime.dwLowDateTime;
    time.HighPart = data.ftLastWriteTime.dwHighDateTime;
    g_stamp = time.QuadPart;
    g_missing = false;
    g_haveStamp = true;
}

bool ImportConfigIfChanged() {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(g_paths.config.c_str(), GetFileExInfoStandard, &data)) {
        if (!g_haveStamp || !g_missing) {
            g_config = DefaultConfig();
            g_missing = true;
            g_haveStamp = true;
            g_stamp = 0;
            return true;
        }
        return false;
    }
    ULARGE_INTEGER time{};
    time.LowPart = data.ftLastWriteTime.dwLowDateTime;
    time.HighPart = data.ftLastWriteTime.dwHighDateTime;
    if (g_haveStamp && !g_missing && time.QuadPart == g_stamp) return false;
    g_config = ReadConfig();
    g_stamp = time.QuadPart;
    g_missing = false;
    g_haveStamp = true;
    return true;
}

bool DiskSaysDisabled() {
    if (!FileExists(g_paths.config)) return false;
    try {
        std::wstring text = ReadFileText(g_paths.config);
        std::wstring lower = Lower(text);
        return lower.find(L"\"enabled\": false") != std::wstring::npos || lower.find(L"\"enabled\":false") != std::wstring::npos;
    } catch (...) {
        return false;
    }
}

bool DiskSaysDomainsOff() {
    if (!FileExists(g_paths.config)) return false;
    try {
        std::wstring text = ReadFileText(g_paths.config);
        std::wstring lower = Lower(text);
        return lower.find(L"\"domainsenabled\": false") != std::wstring::npos || lower.find(L"\"domainsenabled\":false") != std::wstring::npos;
    } catch (...) {
        return false;
    }
}

void ForceRootOff(const std::wstring& root) {
    Paths saved = g_paths;
    SetPaths(root);
    if (FileExists(g_paths.config)) {
        try {
            Config config = ReadConfig();
            config.enabled = false;
            config.domainsEnabled = false;
            for (auto& app : config.apps) app.ruleName.clear();
            for (auto& domain : config.domains) domain.ruleName.clear();
            SaveConfig(config);
        } catch (...) {
        }
    }
    DeleteFileW(g_paths.armed.c_str());
    g_paths = saved;
}
