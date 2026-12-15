#include "ks.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <ipexport.h>
#include <icmpapi.h>
#include <iphlpapi.h>
#include <netioapi.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <memory>

namespace {

constexpr COLORREF kBg = RGB(28, 31, 42);
constexpr COLORREF kCard = RGB(37, 41, 56);
constexpr COLORREF kText = RGB(244, 246, 251);
constexpr COLORREF kMuted = RGB(168, 176, 196);
constexpr COLORREF kGreen = RGB(46, 196, 138);
constexpr COLORREF kGreenBg = RGB(22, 48, 42);
constexpr COLORREF kRed = RGB(232, 84, 106);
constexpr COLORREF kRedBg = RGB(56, 28, 36);
constexpr COLORREF kBlue = RGB(47, 111, 237);
constexpr COLORREF kButton = RGB(55, 60, 82);

constexpr int IDC_LANG = 101;
constexpr int IDC_ADD = 102;
constexpr int IDC_REMOVE = 103;
constexpr int IDC_ADAPTER = 104;
constexpr int IDC_SHORTCUT = 105;
constexpr int IDC_LAN = 106;
constexpr int IDC_START = 107;
constexpr int IDC_TOGGLE = 108;
constexpr int IDC_LIST = 109;
constexpr int IDC_DOM_ADD = 110;
constexpr int IDC_DOM_REMOVE = 111;
constexpr int IDC_DOM_ADAPTER = 112;
constexpr int IDC_DOM_SWITCH = 113;
constexpr int IDC_DOM_EDIT = 117;
constexpr int IDC_DOMAINS = 114;
constexpr int IDC_DOM_LIST = 115;
constexpr int IDC_PING = 116;
constexpr int IDC_PING_EDIT = 801;
constexpr int IDC_PING_LIST = 802;
constexpr int IDC_PING_GO = 803;
constexpr int IDC_PAGE_NET = 130;
constexpr int IDC_PAGE_CLOCK = 131;
constexpr int IDC_CLOCK_ADD = 132;
constexpr int IDC_CLOCK_REMOVE = 133;
constexpr int IDC_CLOCK_ZONE = 134;
constexpr int IDC_CLOCK_RUN = 135;
constexpr int IDC_CLOCK_LIST = 136;
constexpr int IDC_ZONE_SEARCH = 137;
constexpr int IDC_ZONE_LIST = 138;
constexpr UINT WM_PING_HIT = WM_APP + 31;
constexpr UINT WM_PING_DONE = WM_APP + 32;
constexpr int IDC_DOMAIN_EDIT = 510;
constexpr int IDM_OPEN = 401;
constexpr int IDM_TOGGLE = 402;
constexpr int IDM_LANG = 403;
constexpr int IDM_EXIT = 404;
constexpr int IDM_EXITOFF = 405;
constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_APP_TICK = WM_APP + 2;
constexpr UINT WM_APP_REBUILD = WM_APP + 3;
constexpr UINT WM_FILL_ADAPTERS = WM_APP + 30;
constexpr int IDC_SEARCH = 501;
constexpr int IDC_TABS = 502;
constexpr int IDC_LIST_RUN = 503;
constexpr int IDC_LIST_MENU = 504;
constexpr int IDC_REFRESH = 506;
constexpr int IDC_FILE = 507;
constexpr int IDC_PICKED = 508;
constexpr int IDC_ADAPTER_SEARCH = 509;
constexpr int IDC_ADAPTER_LIST = 601;
constexpr int IDC_SIBLING_LIST = 701;

HWND g_hwnd = nullptr;
HWND g_panel = nullptr;
HWND g_list = nullptr;
HWND g_domList = nullptr;
HWND g_domains = nullptr;
HWND g_domCaption = nullptr;
HWND g_toggle = nullptr;
HWND g_lan = nullptr;
HWND g_start = nullptr;
HWND g_apps = nullptr;
HWND g_subtitle = nullptr;
HWND g_hint = nullptr;
HWND g_add = nullptr;
HWND g_removeBtn = nullptr;
HWND g_adapterBtn = nullptr;
HWND g_shortcut = nullptr;
HWND g_domSwitch = nullptr;
HWND g_domAdapter = nullptr;
HWND g_domEdit = nullptr;
HWND g_domRemove = nullptr;
HWND g_domAdd = nullptr;
HWND g_ping = nullptr;
HWND g_pageNet = nullptr;
HWND g_pageClock = nullptr;
HWND g_clockNow = nullptr;
HWND g_clockCaption = nullptr;
HWND g_clockList = nullptr;
HWND g_clockRun = nullptr;
HWND g_clockZone = nullptr;
HWND g_clockRemove = nullptr;
HWND g_clockAdd = nullptr;
HWND g_clockHint = nullptr;
int g_page = 0;
bool g_clockFill = false;
std::vector<std::wstring> g_clockRowIds;
HMENU g_menu = nullptr;
HIMAGELIST g_images = nullptr;
HFONT g_font = nullptr;
HFONT g_fontBold = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontSmall = nullptr;
HBRUSH g_brBg = nullptr;
HBRUSH g_brCard = nullptr;
HBRUSH g_brPanel = nullptr;
int g_dpi = 96;
bool g_uiLock = false;
bool g_reallyExit = false;
bool g_toldTray = false;
bool g_ticking = false;
bool g_tray = false;
std::wstring g_listedReady;
std::wstring g_seenReady;
bool g_seenInit = false;
bool g_addAccepted = false;
std::vector<std::wstring> g_rowIds;
std::vector<std::wstring> g_domRowIds;
std::map<std::wstring, int> g_icons;
std::wstring g_statusBig;
std::wstring g_statusDetail;
COLORREF g_statusColor = kText;
COLORREF g_detailColor = kMuted;
NOTIFYICONDATAW g_nid{};
HICON g_icon = nullptr;
COLORREF g_iconColor = 0;
std::wstring g_waitText;

int S(int value) { return MulDiv(value, g_dpi, 96); }

HFONT MakeFont(int points, int weight) {
    return CreateFontW(-MulDiv(points, g_dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

int ShowMessage(HWND owner, const std::wstring& text, UINT flags) {
    if (Persian()) flags |= MB_RTLREADING | MB_RIGHT;
    std::wstring title = T(L"appTitle");
    return MessageBoxW(owner, text.c_str(), title.c_str(), flags);
}

bool Ask(HWND owner, const std::wstring& text) {
    return ShowMessage(owner, text, MB_YESNO | MB_ICONQUESTION) == IDYES;
}

void Info(const std::wstring& text) { ShowMessage(g_hwnd, text, MB_OK | MB_ICONINFORMATION); }
void Warn(const std::wstring& text) { ShowMessage(g_hwnd, text, MB_OK | MB_ICONWARNING); }

LRESULT Colorize(UINT msg, WPARAM wp, LPARAM lp) {
    HDC hdc = reinterpret_cast<HDC>(wp);
    bool edit = msg != WM_CTLCOLORSTATIC;
    bool muted = !edit && GetPropW(reinterpret_cast<HWND>(lp), L"muted") != nullptr;
    SetTextColor(hdc, edit ? kText : (muted ? kMuted : kText));
    SetBkColor(hdc, edit ? kCard : kBg);
    SetBkMode(hdc, OPAQUE);
    return reinterpret_cast<LRESULT>(edit ? g_brCard : g_brBg);
}

void DrawButton(const DRAWITEMSTRUCT* item) {
    COLORREF color = static_cast<COLORREF>(reinterpret_cast<ULONG_PTR>(GetPropW(item->hwndItem, L"bg")));
    if (!color) color = kButton;
    if (item->itemState & ODS_SELECTED) {
        color = RGB(GetRValue(color) * 4 / 5, GetGValue(color) * 4 / 5, GetBValue(color) * 4 / 5);
    }
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(item->hDC, &item->rcItem, brush);
    DeleteObject(brush);
    SetBkMode(item->hDC, TRANSPARENT);
    SetTextColor(item->hDC, RGB(255, 255, 255));
    HFONT font = item->CtlID == IDC_TOGGLE ? g_fontBold : g_font;
    HFONT old = static_cast<HFONT>(SelectObject(item->hDC, font));
    wchar_t text[256];
    GetWindowTextW(item->hwndItem, text, 256);
    RECT rect = item->rcItem;
    UINT format = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
    if (Persian()) format |= DT_RTLREADING;
    DrawTextW(item->hDC, text, -1, &rect, format);
    if (item->itemState & ODS_FOCUS) DrawFocusRect(item->hDC, &item->rcItem);
    SelectObject(item->hDC, old);
}

void PaintStatus(HWND hwnd, HDC hdc) {
    RECT rect{};
    GetClientRect(hwnd, &rect);
    FillRect(hdc, &rect, g_brPanel);
    SetBkMode(hdc, TRANSPARENT);
    UINT format = DT_NOPREFIX | DT_LEFT | (Persian() ? DT_RTLREADING : 0);
    RECT big = rect;
    big.left += S(16);
    big.right -= S(16);
    big.top += S(14);
    big.bottom = big.top + S(36);
    SetTextColor(hdc, g_statusColor);
    HFONT old = static_cast<HFONT>(SelectObject(hdc, g_fontBold));
    DrawTextW(hdc, g_statusBig.c_str(), -1, &big, format | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    RECT detail = rect;
    detail.left += S(16);
    detail.right -= S(16);
    detail.top = big.bottom + S(6);
    detail.bottom -= S(10);
    SetTextColor(hdc, g_detailColor);
    SelectObject(hdc, g_fontSmall);
    DrawTextW(hdc, g_statusDetail.c_str(), -1, &detail, format | DT_WORDBREAK);
    SelectObject(hdc, old);
}

LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint{};
        HDC hdc = BeginPaint(hwnd, &paint);
        PaintStatus(hwnd, hdc);
        EndPaint(hwnd, &paint);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND MakeButton(HWND parent, int id, const std::wstring& text, int x, int y, int w, int h, COLORREF color, HFONT font) {
    HWND button = CreateWindowExW(0, L"BUTTON", text.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_inst, nullptr);
    SetPropW(button, L"bg", reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(color)));
    SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return button;
}

HWND MakeLabel(HWND parent, const std::wstring& text, int x, int y, int w, int h, HFONT font, bool muted, bool wrap) {
    DWORD style = WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX;
    if (wrap) style |= SS_EDITCONTROL;
    else style |= SS_CENTERIMAGE;
    DWORD extra = Persian() ? WS_EX_RTLREADING : 0;
    HWND label = CreateWindowExW(extra, L"STATIC", text.c_str(), style, x, y, w, h, parent, nullptr, g_inst, nullptr);
    if (muted) SetPropW(label, L"muted", reinterpret_cast<HANDLE>(1));
    SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return label;
}

HWND MakeCheck(HWND parent, int id, const std::wstring& text, int x, int y, int w, int h) {
    DWORD extra = Persian() ? WS_EX_RTLREADING : 0;
    HWND box = CreateWindowExW(extra, L"BUTTON", text.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_inst, nullptr);
    SendMessageW(box, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SetWindowTheme(box, L"", L"");
    return box;
}

void SetChecks() {
    g_uiLock = true;
    if (g_lan) SendMessageW(g_lan, BM_SETCHECK, g_config.allowLan ? BST_CHECKED : BST_UNCHECKED, 0);
    if (g_start) SendMessageW(g_start, BM_SETCHECK, g_config.startWithWindows ? BST_CHECKED : BST_UNCHECKED, 0);
    g_uiLock = false;
}

int IconFor(const std::wstring& path) {
    auto found = g_icons.find(path);
    if (found != g_icons.end()) return found->second;
    if (!g_images || !FileExists(path)) return -1;
    SHFILEINFOW info{};
    if (!SHGetFileInfoW(path.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_SMALLICON)) return -1;
    int index = ImageList_AddIcon(g_images, info.hIcon);
    DestroyIcon(info.hIcon);
    if (index < 0) return -1;
    g_icons[path] = index;
    return index;
}

void SetTrayIcon(COLORREF color) {
    if (g_icon && g_iconColor == color) return;
    HICON icon = MakeShieldIcon(color);
    if (!icon) return;
    HICON old = g_icon;
    g_icon = icon;
    g_iconColor = color;
    g_nid.hIcon = icon;
    g_nid.uFlags = NIF_ICON;
    if (g_tray) Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    if (g_hwnd) {
        SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
    }
    if (old) DestroyIcon(old);
}

void FillMenu() {
    if (g_menu) DestroyMenu(g_menu);
    g_menu = CreatePopupMenu();
    auto add = [](int id, const std::wstring& text) {
        AppendMenuW(g_menu, MF_STRING, id, text.c_str());
    };
    add(IDM_OPEN, T(L"menuOpen"));
    add(IDM_TOGGLE, g_config.enabled ? T(L"btnOff") : T(L"btnOn"));
    add(IDM_LANG, Persian() ? L"English" : L"فارسی");
    add(IDM_EXIT, T(L"menuExit"));
    add(IDM_EXITOFF, T(L"menuExitOff"));
}

void EnsureTray() {
    if (g_tray) return;
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_icon;
    wcscpy_s(g_nid.szTip, L"KillSwitch");
    g_tray = Shell_NotifyIconW(NIM_ADD, &g_nid) == TRUE;
    g_nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
}

std::wstring PlanText() {
    if (!g_config.enabled) return T(L"linePreview");
    if (g_plan.apps.empty()) return T(L"linePreview");
    int ready = 0;
    int closed = 0;
    std::vector<std::wstring> lines;
    for (const auto& entry : g_plan.apps) {
        std::wstring card = entry.adapter.empty() ? T(L"adapterUnset") : entry.adapter;
        if (entry.ready) {
            ++ready;
            lines.push_back(Format(T(L"appReady"), entry.name, card));
        } else {
            ++closed;
            lines.push_back(Format(T(L"appClosed"), entry.name, card));
        }
    }
    if (lines.size() > 4) return Format(T(L"summaryMix"), std::to_wstring(ready), std::to_wstring(closed));
    return Join(lines, L"\r\n");
}

void RefreshList() {
    if (!g_list) return;
    g_rowIds.clear();
    ListView_DeleteAllItems(g_list);
    int index = 0;
    for (const auto& app : g_config.apps) {
        if (app.path.empty()) continue;
        std::wstring label = app.name;
        if (!FileExists(app.path)) label += L"  " + T(L"missingFile");
        std::wstring adapter = app.adapter.empty() ? T(L"adapterUnset") : app.adapter;
        if (!app.adapter.empty()) {
            const PlanEntry* entry = nullptr;
            for (const auto& item : g_plan.apps) if (item.id == app.id) entry = &item;
            if (entry) adapter += L" " + T(entry->ready ? L"adapterUp" : L"adapterDown");
        }
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_PARAM | LVIF_IMAGE;
        item.iItem = index;
        item.pszText = label.data();
        item.lParam = index;
        item.iImage = IconFor(app.path);
        ListView_InsertItem(g_list, &item);
        ListView_SetItemText(g_list, index, 1, const_cast<wchar_t*>(adapter.c_str()));
        ListView_SetItemText(g_list, index, 2, const_cast<wchar_t*>(app.path.c_str()));
        g_rowIds.push_back(app.id);
        ++index;
    }
}

std::wstring g_workText;

void PumpUi() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, WM_PAINT, WM_PAINT, PM_REMOVE)) DispatchMessageW(&msg);
    PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
}

void ShowWork(const std::wstring& text) {
    bool fresh = text != g_workText;
    g_workText = text;
    if (fresh) Log(text);
    g_statusBig = text;
    g_statusColor = RGB(242, 184, 75);
    g_statusDetail = T(L"workDetail");
    g_detailColor = kMuted;
    if (g_brPanel) DeleteObject(g_brPanel);
    g_brPanel = CreateSolidBrush(kCard);
    if (g_hwnd) {
        SetWindowTextW(g_hwnd, (T(L"appTitle") + L" — " + text).c_str());
        SetCursor(LoadCursor(nullptr, IDC_WAIT));
    }
    if (g_panel) {
        InvalidateRect(g_panel, nullptr, FALSE);
        UpdateWindow(g_panel);
    }
    PumpUi();
}

void RefreshClockNow();

void UpdateView() {
    g_workText.clear();
    if (g_hwnd) {
        SetWindowTextW(g_hwnd, T(L"appTitle").c_str());
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
    }
    bool on = g_config.enabled;
    bool domOn = g_config.domainsEnabled;
    bool ready = g_plan.allReady;
    bool closed = g_plan.anyClosed;
    bool domainClosed = DomainAttention(g_plan.adapters);
    bool appsTrouble = on && (closed || !ready);
    bool trouble = appsTrouble || domainClosed;
    COLORREF panel = kCard;
    COLORREF status = kText;
    std::wstring big = T(L"statusOff");
    std::wstring button = T(L"btnOn");
    COLORREF buttonColor = kGreen;
    if (!on && !domOn) {
        panel = kCard;
    } else if (!trouble) {
        panel = kGreenBg;
        status = kGreen;
        big = on ? T(L"statusReady") : T(L"domainStatusReady");
        if (on) {
            button = T(L"btnOff");
            buttonColor = kRed;
        }
    } else {
        panel = kRedBg;
        status = kRed;
        if (appsTrouble) big = T(L"statusClosed");
        else big = T(L"domainStatusClosed");
        if (on) {
            button = T(L"btnOff");
            buttonColor = kRed;
        }
    }
    if (g_brPanel) DeleteObject(g_brPanel);
    g_brPanel = CreateSolidBrush(panel);
    g_statusBig = big;
    g_statusColor = status;
    if (!g_lastError.empty()) {
        g_statusDetail = g_lastError;
        g_detailColor = kRed;
    } else {
        std::wstring detail;
        if (on) detail = PlanText();
        else if (!domOn) detail = T(L"linePreview");
        if (domOn) {
            std::wstring summary = DomainSummary(g_plan.adapters);
            if (!detail.empty() && !summary.empty()) detail += L"\r\n";
            detail += summary;
        }
        if (detail.empty()) detail = T(L"linePreview");
        g_statusDetail = detail;
        g_detailColor = kMuted;
    }
    if (g_panel) InvalidateRect(g_panel, nullptr, TRUE);
    if (g_toggle) {
        SetWindowTextW(g_toggle, button.c_str());
        SetPropW(g_toggle, L"bg", reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(buttonColor)));
        InvalidateRect(g_toggle, nullptr, TRUE);
    }
    if (g_apps) SetWindowTextW(g_apps, Format(T(L"apps"), std::to_wstring(g_config.apps.size())).c_str());
    if (g_clockCaption) SetWindowTextW(g_clockCaption, Format(T(L"clockApps"), std::to_wstring(g_config.clocks.size())).c_str());
    if (g_page == 1) RefreshClockNow();
    if (g_domCaption) SetWindowTextW(g_domCaption, Format(T(L"domains"), std::to_wstring(g_config.domains.size())).c_str());
    if (g_domains) {
        g_uiLock = true;
        SendMessageW(g_domains, BM_SETCHECK, g_config.domainsEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        g_uiLock = false;
    }
    std::wstring tip = !on ? T(L"tipOff") : (ready && !closed ? T(L"tipUp") : T(L"tipDown"));
    if (g_tray) {
        g_nid.uFlags = NIF_TIP;
        wcsncpy_s(g_nid.szTip, tip.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
    COLORREF icon = kMuted;
    if (on && ready && !closed) icon = kGreen;
    else if (on) icon = kRed;
    SetTrayIcon(icon);
    if (g_menu) {
        std::wstring toggle = on ? T(L"btnOff") : T(L"btnOn");
        ModifyMenuW(g_menu, IDM_TOGGLE, MF_BYCOMMAND | MF_STRING, IDM_TOGGLE, toggle.c_str());
    }
}

void NoteBalloon() {
    std::wstring key = ReadyKey(g_plan);
    if (!g_seenInit) {
        g_seenInit = true;
        g_seenReady = key;
        return;
    }
    if (key == g_seenReady) return;
    g_seenReady = key;
    if (!g_config.enabled || !g_tray) return;
    if (g_plan.anyClosed) {
        g_nid.uFlags = NIF_INFO;
        wcsncpy_s(g_nid.szInfoTitle, T(L"appTitle").c_str(), _TRUNCATE);
        wcsncpy_s(g_nid.szInfo, T(L"balloonDown").c_str(), _TRUNCATE);
        g_nid.dwInfoFlags = NIIF_WARNING;
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    } else {
        g_nid.uFlags = NIF_INFO;
        wcsncpy_s(g_nid.szInfoTitle, T(L"appTitle").c_str(), _TRUNCATE);
        wcsncpy_s(g_nid.szInfo, T(L"balloonUp").c_str(), _TRUNCATE);
        g_nid.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
}

void RefreshDomainList() {
    if (!g_domList) return;
    std::vector<std::wstring> keep;
    int selected = -1;
    while ((selected = ListView_GetNextItem(g_domList, selected, LVNI_SELECTED)) != -1) {
        if (selected >= 0 && selected < static_cast<int>(g_domRowIds.size())) keep.push_back(g_domRowIds[static_cast<size_t>(selected)]);
    }
    g_domRowIds.clear();
    ListView_DeleteAllItems(g_domList);
    std::vector<DomainBlock> blocks = CollectDomainBlocks(g_plan.adapters);
    int index = 0;
    for (const auto& domain : g_config.domains) {
        std::wstring status = T(L"domainOff");
        if (g_config.domainsEnabled && domain.enabled) {
            if (domain.adapter.empty()) status = T(L"domainNoCard");
            else {
                const DomainBlock* block = nullptr;
                for (const auto& item : blocks) if (item.id == domain.id) block = &item;
                status = (block && block->ready) ? Format(T(L"domainOpen"), std::to_wstring(block->addresses.size())) : T(L"domainClosed");
            }
        }
        std::wstring adapter = domain.adapter.empty() ? T(L"adapterUnset") : domain.adapter;
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = index;
        item.pszText = const_cast<wchar_t*>(domain.name.c_str());
        ListView_InsertItem(g_domList, &item);
        ListView_SetItemText(g_domList, index, 1, const_cast<wchar_t*>(adapter.c_str()));
        ListView_SetItemText(g_domList, index, 2, const_cast<wchar_t*>(status.c_str()));
        bool hit = false;
        for (const auto& id : keep) if (id == domain.id) hit = true;
        if (hit) ListView_SetItemState(g_domList, index, LVIS_SELECTED, LVIS_SELECTED);
        g_domRowIds.push_back(domain.id);
        ++index;
    }
}

void RefreshPlan() {
    g_plan = BuildPlan(LiveAdapters());
    std::wstring key = ReadyKey(g_plan) + L"#" + DomainStateKey(g_plan.adapters);
    if (key != g_listedReady) {
        g_listedReady = key;
        RefreshList();
        RefreshDomainList();
    }
}

bool ApplyNow() {
    NoteWork(T(L"workFirewall"));
    bool ok = true;
    try {
        RefreshPlan();
        std::wstring signature = RuleSignature(g_plan);
        if (signature != g_lastSignature) SyncRules(&g_plan);
        RefreshList();
    } catch (const KsError& error) {
        Log(error.message);
        g_lastError = error.message;
        ok = false;
    }
    UpdateView();
    SetCursor(LoadCursor(nullptr, IDC_ARROW));
    return ok;
}

void Tick() {
    if (g_ticking) return;
    g_ticking = true;
    JoinDomainMonitor();
    try {
        bool reloaded = ImportConfigIfChanged();
        PublishDomainWatch();
        if (reloaded) {
            RefreshList();
            RefreshDomainList();
            SetChecks();
        }
        try {
            RefreshPlan();
        } catch (const KsError& error) {
            g_lastError = Format(T(L"netFail"), error.message);
            UpdateView();
            g_ticking = false;
            return;
        }
        NoteBalloon();
        std::wstring signature = RuleSignature(g_plan);
        if (signature == g_lastSignature && !reloaded) {
            g_lastError.clear();
            UpdateView();
            g_ticking = false;
            return;
        }
        if (g_nextSync && GetTickCount64() < g_nextSync && !reloaded) {
            UpdateView();
            g_ticking = false;
            return;
        }
        try {
            NoteWork(T(L"workFirewall"));
            SyncRules(&g_plan);
            g_nextSync = 0;
        } catch (const KsError& error) {
            Log(error.message);
            g_lastError = error.message;
            g_nextSync = GetTickCount64() + 15000;
        }
        UpdateView();
    } catch (const KsError& error) {
        Log(error.message);
        g_lastError = error.message;
        UpdateView();
    } catch (...) {
        Log(L"tick failed");
        g_lastError = L"tick failed";
        UpdateView();
    }
    g_ticking = false;
}

std::vector<std::wstring> SelectedIds() {
    std::vector<std::wstring> ids;
    if (!g_list) return ids;
    int index = -1;
    while ((index = ListView_GetNextItem(g_list, index, LVNI_SELECTED)) != -1) {
        if (index >= 0 && index < static_cast<int>(g_rowIds.size())) ids.push_back(g_rowIds[index]);
    }
    return ids;
}

struct AdapterRow {
    std::wstring name;
    std::wstring description;
    bool up = false;
};

struct AddState {
    std::vector<PickedApp> running;
    std::vector<PickedApp> menu;
    std::vector<PickedApp> shownRun;
    std::vector<PickedApp> shownMenu;
    std::map<std::wstring, PickedApp> selected;
    std::vector<AdapterRow> adapters;
    std::vector<AdapterRow> shownAdapters;
    bool menuLoaded = false;
    bool fillLock = false;
    bool accepted = false;
    std::vector<PickedApp> result;
    HWND search = nullptr;
    HWND tabs = nullptr;
    HWND listRun = nullptr;
    HWND listMenu = nullptr;
    HWND adapterSearch = nullptr;
    HWND adapterList = nullptr;
    HWND adapterCount = nullptr;
    HWND picked = nullptr;
};

struct PickState {
    std::vector<std::wstring> ids;
    std::vector<AdapterRow> adapters;
    std::vector<AdapterRow> shown;
    bool accepted = false;
    std::wstring chosen;
    HWND list = nullptr;
    HWND search = nullptr;
    HWND count = nullptr;
};

struct SiblingState {
    std::vector<std::wstring> paths;
    std::vector<std::wstring> chosen;
    HWND list = nullptr;
};

void RunModal(HWND dialog, HWND owner) {
    EnableWindow(owner, FALSE);
    ShowWindow(dialog, SW_SHOW);
    MSG msg{};
    while (IsWindow(dialog) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_QUIT) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            wchar_t cls[32];
            GetClassNameW(msg.hwnd, cls, 32);
            if (_wcsicmp(cls, L"BUTTON") != 0) {
                SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                continue;
            }
        }
        if (!IsDialogMessageW(dialog, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
}

std::vector<Adapter> SortedAdapters(bool live) {
    if (live || g_plan.adapters.empty()) {
        try {
            RefreshPlan();
            RefreshList();
        } catch (const KsError& error) {
            Warn(Format(T(L"netFail"), error.message));
        }
    }
    std::vector<Adapter> rows = g_plan.adapters;
    std::sort(rows.begin(), rows.end(), [](const Adapter& a, const Adapter& b) {
        if (a.upWithIp != b.upWithIp) return a.upWithIp && !b.upWithIp;
        return CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    return rows;
}

void FillChecks(HWND list, const std::vector<PickedApp>& rows, const std::wstring& query, const std::map<std::wstring, PickedApp>& selected, std::vector<PickedApp>& shown, bool& lock) {
    lock = true;
    shown.clear();
    ListView_DeleteAllItems(list);
    int index = 0;
    for (const auto& row : rows) {
        if (!query.empty()) {
            std::wstring blob = Lower(row.name + L" " + row.path);
            if (blob.find(Lower(query)) == std::wstring::npos) continue;
        }
        shown.push_back(row);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = index;
        item.pszText = const_cast<wchar_t*>(row.name.c_str());
        ListView_InsertItem(list, &item);
        ListView_SetItemText(list, index, 1, const_cast<wchar_t*>(row.path.c_str()));
        if (selected.find(Lower(row.path)) != selected.end()) ListView_SetCheckState(list, index, TRUE);
        ++index;
    }
    lock = false;
}

std::wstring AdapterStatus(const AdapterRow& row) {
    return T(row.up ? L"statusUp" : L"statusDown");
}

bool AdapterMatches(const AdapterRow& row, const std::wstring& query) {
    if (query.empty()) return true;
    std::wstring blob = Lower(row.name + L" " + row.description + L" " + AdapterStatus(row));
    return blob.find(Lower(query)) != std::wstring::npos;
}

std::vector<AdapterRow> CollectAdapters(bool live) {
    std::vector<AdapterRow> rows;
    for (const auto& row : SortedAdapters(live)) {
        if (row.name.empty()) continue;
        rows.push_back({row.name, row.description, row.upWithIp});
    }
    return rows;
}

void SetCue(HWND edit, const std::wstring& text) {
    SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
}

LRESULT CALLBACK HeaderProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint{};
        HDC hdc = BeginPaint(hwnd, &paint);
        RECT rect{};
        GetClientRect(hwnd, &rect);
        HBRUSH brush = CreateSolidBrush(RGB(48, 52, 70));
        FillRect(hdc, &rect, brush);
        DeleteObject(brush);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kMuted);
        HFONT old = static_cast<HFONT>(SelectObject(hdc, g_fontSmall ? g_fontSmall : g_font));
        int count = Header_GetItemCount(hwnd);
        for (int i = 0; i < count; ++i) {
            RECT item{};
            if (!Header_GetItemRect(hwnd, i, &item)) continue;
            wchar_t text[160]{};
            HDITEMW column{};
            column.mask = HDI_TEXT;
            column.pszText = text;
            column.cchTextMax = 160;
            Header_GetItem(hwnd, i, &column);
            item.left += S(10);
            item.right -= S(8);
            UINT format = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | (Persian() ? (DT_RIGHT | DT_RTLREADING) : DT_LEFT);
            DrawTextW(hdc, text, -1, &item, format);
        }
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(68, 74, 98));
        HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, pen));
        MoveToEx(hdc, rect.left, rect.bottom - 1, nullptr);
        LineTo(hdc, rect.right, rect.bottom - 1);
        SelectObject(hdc, oldPen);
        DeleteObject(pen);
        SelectObject(hdc, old);
        EndPaint(hwnd, &paint);
        return 0;
    }
    auto base = reinterpret_cast<WNDPROC>(GetPropW(hwnd, L"base"));
    return CallWindowProcW(base, hwnd, msg, wp, lp);
}

void StyleAdapterList(HWND list) {
    HWND header = ListView_GetHeader(list);
    if (!header) return;
    SetWindowTheme(header, L"", L"");
    LONG_PTR previous = SetWindowLongPtrW(header, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HeaderProc));
    SetPropW(header, L"base", reinterpret_cast<HANDLE>(previous));
}

LRESULT DrawAdapterRows(NMLVCUSTOMDRAW* draw, const std::vector<AdapterRow>& shown) {
    switch (draw->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        int index = static_cast<int>(draw->nmcd.dwItemSpec);
        bool selected = (ListView_GetItemState(draw->nmcd.hdr.hwndFrom, index, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        draw->clrTextBk = selected ? RGB(47, 78, 150) : ((index % 2) ? RGB(32, 36, 50) : kCard);
        bool up = index >= 0 && index < static_cast<int>(shown.size()) && shown[static_cast<size_t>(index)].up;
        if (draw->iSubItem == 1) draw->clrText = up ? kGreen : RGB(214, 122, 136);
        else draw->clrText = selected ? RGB(255, 255, 255) : kText;
        return CDRF_NEWFONT;
    }
    default:
        return CDRF_DODEFAULT;
    }
}

std::wstring SelectedAdapter(HWND list, const std::vector<AdapterRow>& shown) {
    int index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (index < 0 || index >= static_cast<int>(shown.size())) return L"";
    return shown[static_cast<size_t>(index)].name;
}

void ShowAdapterRows(HWND list, HWND count, const std::vector<AdapterRow>& all, const std::wstring& query, const std::wstring& keep, std::vector<AdapterRow>& shown) {
    std::wstring previous = keep;
    if (previous.empty()) previous = SelectedAdapter(list, shown);
    shown.clear();
    ListView_DeleteAllItems(list);
    int select = -1;
    for (const auto& row : all) {
        if (!AdapterMatches(row, query)) continue;
        int index = static_cast<int>(shown.size());
        shown.push_back(row);
        std::wstring status = std::wstring(L"●  ") + AdapterStatus(shown.back());
        std::wstring detail = shown.back().description.empty() ? L"—" : shown.back().description;
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = index;
        item.pszText = const_cast<wchar_t*>(shown.back().name.c_str());
        ListView_InsertItem(list, &item);
        ListView_SetItemText(list, index, 1, status.data());
        ListView_SetItemText(list, index, 2, detail.data());
        if (!previous.empty() && IeEquals(row.name, previous)) select = index;
    }
    if (select < 0 && shown.size() == 1) select = 0;
    if (select >= 0) {
        ListView_SetItemState(list, select, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, select, FALSE);
    } else if (!shown.empty()) {
        ListView_EnsureVisible(list, 0, FALSE);
    }
    InvalidateRect(list, nullptr, TRUE);
    if (count) SetWindowTextW(count, Format(T(L"adapterCount"), std::to_wstring(shown.size()), std::to_wstring(all.size())).c_str());
}

void AddColumn(HWND list, const std::wstring& text, int width);

void AddAdapterColumns(HWND list) {
    RECT rect{};
    GetClientRect(list, &rect);
    int width = rect.right - rect.left - GetSystemMetrics(SM_CXVSCROLL) - S(6);
    if (width < S(280)) width = S(640);
    int status = S(96);
    int name = S(188);
    int detail = width - status - name;
    if (detail < S(80)) detail = S(80);
    AddColumn(list, T(L"colAdapter"), name);
    AddColumn(list, T(L"colStatus"), status);
    AddColumn(list, T(L"colDetail"), detail);
}

LRESULT CALLBACK AddProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<AddState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* created = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
        return 0;
    }
    if (msg == WM_DRAWITEM) {
        DrawButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) return Colorize(msg, wp, lp);
    if (msg == WM_CLOSE) {
        DestroyWindow(hwnd);
        return 0;
    }
    if (!state) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_FILL_ADAPTERS) {
        wchar_t query[256]{};
        if (state->adapterSearch) GetWindowTextW(state->adapterSearch, query, 256);
        if (state->adapters.empty()) state->adapters = CollectAdapters(false);
        ShowAdapterRows(state->adapterList, state->adapterCount, state->adapters, query, L"", state->shownAdapters);
        return 0;
    }
    if (msg == WM_NOTIFY) {
        auto* note = reinterpret_cast<NMHDR*>(lp);
        if (note->hwndFrom == state->adapterList && note->code == NM_CUSTOMDRAW) {
            return DrawAdapterRows(reinterpret_cast<NMLVCUSTOMDRAW*>(lp), state->shownAdapters);
        }
        if (note->code == TCN_SELCHANGE && note->hwndFrom == state->tabs) {
            int page = TabCtrl_GetCurSel(state->tabs);
            ShowWindow(state->listRun, page == 0 ? SW_SHOW : SW_HIDE);
            ShowWindow(state->listMenu, page == 1 ? SW_SHOW : SW_HIDE);
            if (page == 1 && !state->menuLoaded) {
                SetCursor(LoadCursor(nullptr, IDC_WAIT));
                state->menu = StartMenuApps();
                state->menuLoaded = true;
                wchar_t query[256];
                GetWindowTextW(state->search, query, 256);
                FillChecks(state->listMenu, state->menu, query, state->selected, state->shownMenu, state->fillLock);
                SetCursor(LoadCursor(nullptr, IDC_ARROW));
            }
        }
        if (note->code == LVN_ITEMCHANGED) {
            auto* item = reinterpret_cast<NMLISTVIEW*>(lp);
            if (state->fillLock || !(item->uChanged & LVIF_STATE)) return 0;
            UINT was = item->uOldState & LVIS_STATEIMAGEMASK;
            UINT now = item->uNewState & LVIS_STATEIMAGEMASK;
            if (was == now || item->iItem < 0) return 0;
            bool mine = item->hdr.hwndFrom == state->listRun;
            auto& shown = mine ? state->shownRun : state->shownMenu;
            if (item->iItem >= static_cast<int>(shown.size())) return 0;
            PickedApp row = shown[item->iItem];
            std::wstring key = Lower(row.path);
            if (now == INDEXTOSTATEIMAGEMASK(2)) state->selected[key] = row;
            else state->selected.erase(key);
            SetWindowTextW(state->picked, Format(T(L"picked"), std::to_wstring(state->selected.size())).c_str());
        }
        return 0;
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (id == IDC_SEARCH && code == EN_CHANGE) {
            wchar_t query[256];
            GetWindowTextW(state->search, query, 256);
            FillChecks(state->listRun, state->running, query, state->selected, state->shownRun, state->fillLock);
            if (state->menuLoaded) FillChecks(state->listMenu, state->menu, query, state->selected, state->shownMenu, state->fillLock);
            return 0;
        }
        if (id == IDC_ADAPTER_SEARCH && code == EN_CHANGE) {
            wchar_t query[256];
            GetWindowTextW(state->adapterSearch, query, 256);
            ShowAdapterRows(state->adapterList, state->adapterCount, state->adapters, query, L"", state->shownAdapters);
            return 0;
        }
        if (id == IDC_REFRESH) {
            SetCursor(LoadCursor(nullptr, IDC_WAIT));
            wchar_t query[256]{};
            GetWindowTextW(state->adapterSearch, query, 256);
            std::wstring keep = SelectedAdapter(state->adapterList, state->shownAdapters);
            state->adapters = CollectAdapters(true);
            ShowAdapterRows(state->adapterList, state->adapterCount, state->adapters, query, keep, state->shownAdapters);
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return 0;
        }
        if (id == IDC_FILE) {
            std::wstring filter = T(L"fileFilter");
            for (auto& ch : filter) if (ch == L'|') ch = L'\0';
            filter.push_back(L'\0');
            std::wstring title = T(L"fileTitle");
            std::wstring buffer(65536, L'\0');
            OPENFILENAMEW open{};
            open.lStructSize = sizeof(open);
            open.hwndOwner = hwnd;
            open.lpstrFilter = filter.c_str();
            open.lpstrFile = buffer.data();
            open.nMaxFile = static_cast<DWORD>(buffer.size());
            open.lpstrTitle = title.c_str();
            open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
            if (!GetOpenFileNameW(&open)) return 0;
            std::vector<std::wstring> files;
            const wchar_t* cursor = buffer.c_str();
            std::wstring first = cursor;
            cursor += first.size() + 1;
            if (*cursor == 0) files.push_back(first);
            else {
                while (*cursor) {
                    files.push_back(first + L"\\" + cursor);
                    cursor += wcslen(cursor) + 1;
                }
            }
            for (const auto& file : files) {
                std::wstring resolved = ResolveUserPath(file);
                if (resolved.empty()) {
                    ShowMessage(hwnd, Format(T(L"badFile"), file), MB_OK | MB_ICONWARNING);
                    continue;
                }
                PickedApp row{FileNameNoExt(resolved), resolved, true, L""};
                state->selected[Lower(resolved)] = row;
            }
            SetWindowTextW(state->picked, Format(T(L"picked"), std::to_wstring(state->selected.size())).c_str());
            return 0;
        }
        if (id == IDOK) {
            if (state->adapters.empty()) {
                ShowMessage(hwnd, T(L"noAdapters"), MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            std::wstring chosen = SelectedAdapter(state->adapterList, state->shownAdapters);
            if (chosen.empty()) {
                ShowMessage(hwnd, T(L"needAdapter"), MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            for (auto& item : state->selected) {
                item.second.adapter = chosen;
                state->result.push_back(item.second);
            }
            state->accepted = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDCANCEL) {
            DestroyWindow(hwnd);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void PlaceListInTabs(HWND dialog, HWND tabs, HWND list) {
    RECT rect{};
    GetClientRect(tabs, &rect);
    TabCtrl_AdjustRect(tabs, FALSE, &rect);
    MapWindowPoints(tabs, dialog, reinterpret_cast<POINT*>(&rect), 2);
    SetWindowPos(list, HWND_TOP, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, 0);
}

HWND MakeList(HWND parent, int id, int x, int y, int w, int h, bool checks) {
    DWORD extra = Persian() ? WS_EX_RTLREADING : 0;
    HWND list = CreateWindowExW(extra | WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS,
        x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_inst, nullptr);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP | (checks ? LVS_EX_CHECKBOXES : 0));
    ListView_SetBkColor(list, kCard);
    ListView_SetTextBkColor(list, kCard);
    ListView_SetTextColor(list, kText);
    SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SetWindowTheme(list, L"", L"");
    return list;
}

void AddColumn(HWND list, const std::wstring& text, int width) {
    LVCOLUMNW column{};
    column.mask = LVCF_TEXT | LVCF_WIDTH;
    column.cx = width;
    column.pszText = const_cast<wchar_t*>(text.c_str());
    ListView_InsertColumn(list, Header_GetItemCount(ListView_GetHeader(list)), &column);
}

std::vector<PickedApp> ShowAddDialog(const std::vector<PickedApp>& running) {
    AddState state;
    state.running = running;
    DWORD extra = WS_EX_DLGMODALFRAME | (Persian() ? (WS_EX_LAYOUTRTL | WS_EX_RTLREADING) : 0);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0, 0, S(760), S(668)};
    AdjustWindowRectEx(&bounds, style, FALSE, extra);
    std::wstring title = T(L"addTitle");
    HWND dialog = CreateWindowExW(extra, L"KsAdd", title.c_str(), style,
        CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
        g_hwnd, nullptr, g_inst, &state);
    if (!dialog) return {};
    DWORD reading = Persian() ? WS_EX_RTLREADING : 0;
    state.search = CreateWindowExW(reading, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        S(20), S(16), S(720), S(28), dialog, reinterpret_cast<HMENU>(IDC_SEARCH), g_inst, nullptr);
    SendMessageW(state.search, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    state.tabs = CreateWindowExW(reading, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS,
        S(20), S(56), S(720), S(268), dialog, reinterpret_cast<HMENU>(IDC_TABS), g_inst, nullptr);
    SendMessageW(state.tabs, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    TCITEMW page{};
    page.mask = TCIF_TEXT;
    std::wstring runningText = T(L"tabRunning");
    std::wstring menuText = T(L"tabStart");
    page.pszText = runningText.data();
    TabCtrl_InsertItem(state.tabs, 0, &page);
    page.pszText = menuText.data();
    TabCtrl_InsertItem(state.tabs, 1, &page);
    state.listRun = MakeList(dialog, IDC_LIST_RUN, 0, 0, 10, 10, true);
    state.listMenu = MakeList(dialog, IDC_LIST_MENU, 0, 0, 10, 10, true);
    ShowWindow(state.listMenu, SW_HIDE);
    std::wstring colApp = T(L"colApp");
    std::wstring colPath = T(L"colPath");
    AddColumn(state.listRun, colApp, S(220));
    AddColumn(state.listRun, colPath, S(460));
    AddColumn(state.listMenu, colApp, S(220));
    AddColumn(state.listMenu, colPath, S(460));
    PlaceListInTabs(dialog, state.tabs, state.listRun);
    PlaceListInTabs(dialog, state.tabs, state.listMenu);
    state.picked = MakeLabel(dialog, Format(T(L"picked"), L"0"), S(20), S(332), S(720), S(22), g_font, true, false);
    MakeLabel(dialog, T(L"pickAdapter"), S(20), S(358), S(430), S(22), g_font, false, false);
    state.adapterCount = MakeLabel(dialog, L"", S(450), S(358), S(290), S(22), g_font, true, false);
    state.adapterSearch = CreateWindowExW(reading, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        S(20), S(386), S(540), S(32), dialog, reinterpret_cast<HMENU>(IDC_ADAPTER_SEARCH), g_inst, nullptr);
    SendMessageW(state.adapterSearch, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SetCue(state.adapterSearch, T(L"searchAdapter"));
    MakeButton(dialog, IDC_REFRESH, T(L"btnRefresh"), S(572), S(386), S(168), S(32), kButton, g_font);
    state.adapterList = MakeList(dialog, IDC_ADAPTER_LIST, S(20), S(428), S(720), S(176), false);
    AddAdapterColumns(state.adapterList);
    StyleAdapterList(state.adapterList);
    MakeButton(dialog, IDC_FILE, T(L"btnFile"), S(20), S(618), S(160), S(32), kButton, g_font);
    MakeButton(dialog, IDOK, T(L"btnOk"), S(470), S(618), S(140), S(32), kBlue, g_font);
    MakeButton(dialog, IDCANCEL, T(L"btnCancel"), S(620), S(618), S(120), S(32), kButton, g_font);
    state.adapters = CollectAdapters(false);
    FillChecks(state.listRun, state.running, L"", state.selected, state.shownRun, state.fillLock);
    RECT placed{};
    GetWindowRect(dialog, &placed);
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    int width = placed.right - placed.left;
    int height = placed.bottom - placed.top;
    SetWindowPos(dialog, nullptr, area.left + (area.right - area.left - width) / 2, area.top + (area.bottom - area.top - height) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    PostMessageW(dialog, WM_FILL_ADAPTERS, 0, 0);
    RunModal(dialog, g_hwnd);
    g_addAccepted = state.accepted;
    return state.accepted ? state.result : std::vector<PickedApp>{};
}

LRESULT CALLBACK SiblingProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<SiblingState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* created = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
        return 0;
    }
    if (msg == WM_DRAWITEM) { DrawButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE; }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) return Colorize(msg, wp, lp);
    if (msg == WM_CLOSE) { DestroyWindow(hwnd); return 0; }
    if (!state) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDOK) {
            int count = ListView_GetItemCount(state->list);
            for (int i = 0; i < count && i < static_cast<int>(state->paths.size()); ++i) {
                if (ListView_GetCheckState(state->list, i)) state->chosen.push_back(state->paths[i]);
            }
            DestroyWindow(hwnd);
            return 0;
        }
        if (LOWORD(wp) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

std::vector<std::wstring> ShowSiblings(const std::wstring& exePath) {
    std::wstring dir = exePath;
    auto slash = dir.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    dir.resize(slash);
    std::vector<std::wstring> paths;
    WIN32_FIND_DATAW found{};
    HANDLE handle = FindFirstFileW((dir + L"\\*.exe").c_str(), &found);
    if (handle != INVALID_HANDLE_VALUE) {
        do {
            if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring full = FullPath(dir + L"\\" + found.cFileName);
            if (IeEquals(full, exePath)) continue;
            if (!DeniedReason(full).empty()) continue;
            paths.push_back(full);
        } while (FindNextFileW(handle, &found));
        FindClose(handle);
    }
    if (paths.empty() || paths.size() > 12) return {};
    SiblingState state;
    state.paths = paths;
    DWORD extra = WS_EX_DLGMODALFRAME | (Persian() ? (WS_EX_LAYOUTRTL | WS_EX_RTLREADING) : 0);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0, 0, S(520), S(360)};
    AdjustWindowRectEx(&bounds, style, FALSE, extra);
    std::wstring title = T(L"siblingTitle");
    HWND dialog = CreateWindowExW(extra, L"KsSibling", title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top, g_hwnd, nullptr, g_inst, &state);
    if (!dialog) return {};
    MakeLabel(dialog, T(L"siblingBody"), S(16), S(12), S(488), S(52), g_font, true, true);
    state.list = MakeList(dialog, IDC_SIBLING_LIST, S(16), S(72), S(488), S(220), true);
    AddColumn(state.list, T(L"colApp"), S(460));
    for (int i = 0; i < static_cast<int>(paths.size()); ++i) {
        std::wstring name = FileNameOf(paths[i]);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = name.data();
        ListView_InsertItem(state.list, &item);
    }
    MakeButton(dialog, IDOK, T(L"siblingOk"), S(250), S(304), S(160), S(32), kBlue, g_font);
    MakeButton(dialog, IDCANCEL, T(L"siblingNo"), S(16), S(304), S(140), S(32), kButton, g_font);
    RunModal(dialog, g_hwnd);
    return state.chosen;
}

LRESULT CALLBACK AdapterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<PickState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* created = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
        return 0;
    }
    if (msg == WM_DRAWITEM) { DrawButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE; }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) return Colorize(msg, wp, lp);
    if (msg == WM_CLOSE) { DestroyWindow(hwnd); return 0; }
    if (!state) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_FILL_ADAPTERS) {
        wchar_t query[256]{};
        if (state->search) GetWindowTextW(state->search, query, 256);
        std::wstring keep = state->chosen;
        if (state->adapters.empty()) state->adapters = CollectAdapters(true);
        ShowAdapterRows(state->list, state->count, state->adapters, query, keep, state->shown);
        if (!state->accepted) state->chosen.clear();
        return 0;
    }
    if (msg == WM_NOTIFY) {
        auto* note = reinterpret_cast<NMHDR*>(lp);
        if (note->hwndFrom == state->list && note->code == NM_CUSTOMDRAW) {
            return DrawAdapterRows(reinterpret_cast<NMLVCUSTOMDRAW*>(lp), state->shown);
        }
        if (note->hwndFrom == state->list && note->code == NM_DBLCLK) {
            SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            return 0;
        }
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDC_SEARCH && HIWORD(wp) == EN_CHANGE) {
        wchar_t query[256]{};
        GetWindowTextW(state->search, query, 256);
        ShowAdapterRows(state->list, state->count, state->adapters, query, L"", state->shown);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDC_REFRESH) {
        SetCursor(LoadCursor(nullptr, IDC_WAIT));
        wchar_t query[256]{};
        GetWindowTextW(state->search, query, 256);
        std::wstring keep = SelectedAdapter(state->list, state->shown);
        state->adapters = CollectAdapters(true);
        ShowAdapterRows(state->list, state->count, state->adapters, query, keep, state->shown);
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        if (state->adapters.empty()) {
            ShowMessage(hwnd, T(L"noAdapters"), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        state->chosen = SelectedAdapter(state->list, state->shown);
        if (state->chosen.empty()) {
            ShowMessage(hwnd, T(L"needAdapter"), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        state->accepted = true;
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

struct DomainState {
    bool pickOnly = false;
    bool accepted = false;
    std::wstring name;
    std::wstring adapter;
    std::vector<AdapterRow> adapters;
    std::vector<AdapterRow> shown;
    HWND edit = nullptr;
    HWND list = nullptr;
    HWND search = nullptr;
    HWND count = nullptr;
};

LRESULT CALLBACK DomainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<DomainState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* created = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
        return 0;
    }
    if (msg == WM_DRAWITEM) {
        DrawButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) return Colorize(msg, wp, lp);
    if (msg == WM_CLOSE) { DestroyWindow(hwnd); return 0; }
    if (!state) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_FILL_ADAPTERS) {
        wchar_t query[256]{};
        if (state->search) GetWindowTextW(state->search, query, 256);
        if (state->adapters.empty()) state->adapters = CollectAdapters(false);
        ShowAdapterRows(state->list, state->count, state->adapters, query, state->adapter, state->shown);
        return 0;
    }
    if (msg == WM_NOTIFY) {
        auto* note = reinterpret_cast<NMHDR*>(lp);
        if (note->hwndFrom == state->list && note->code == NM_CUSTOMDRAW) return DrawAdapterRows(reinterpret_cast<NMLVCUSTOMDRAW*>(lp), state->shown);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDC_SEARCH && HIWORD(wp) == EN_CHANGE) {
        wchar_t query[256]{};
        GetWindowTextW(state->search, query, 256);
        ShowAdapterRows(state->list, state->count, state->adapters, query, L"", state->shown);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDC_REFRESH) {
        wchar_t query[256]{};
        GetWindowTextW(state->search, query, 256);
        std::wstring keep = SelectedAdapter(state->list, state->shown);
        state->adapters = CollectAdapters(true);
        ShowAdapterRows(state->list, state->count, state->adapters, query, keep, state->shown);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        if (state->adapters.empty()) {
            ShowMessage(hwnd, T(L"noAdapters"), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        state->adapter = SelectedAdapter(state->list, state->shown);
        if (state->adapter.empty()) {
            ShowMessage(hwnd, T(L"needAdapter"), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        if (!state->pickOnly && state->edit) {
            wchar_t text[256]{};
            GetWindowTextW(state->edit, text, 256);
            state->name = NormalizeDomain(text);
            if (state->name.empty()) {
                ShowMessage(hwnd, T(L"domainBad"), MB_OK | MB_ICONINFORMATION);
                return 0;
            }
        }
        state->accepted = true;
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

DomainState ShowDomainDialog(bool pickOnly, const std::wstring& adapter, const std::wstring& name = L"", bool editing = false, int count = 1) {
    DomainState state;
    state.pickOnly = pickOnly;
    state.adapter = adapter;
    state.name = name;
    DWORD extra = WS_EX_DLGMODALFRAME | (Persian() ? (WS_EX_LAYOUTRTL | WS_EX_RTLREADING) : 0);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    int height = pickOnly ? 560 : 640;
    RECT bounds{0, 0, S(720), S(height)};
    AdjustWindowRectEx(&bounds, style, FALSE, extra);
    const wchar_t* titleKey = L"addDomainTitle";
    if (pickOnly) titleKey = L"adapterTitle";
    else if (editing) titleKey = L"editDomainTitle";
    std::wstring title = T(titleKey);
    HWND dialog = CreateWindowExW(extra, L"KsDomain", title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top, g_hwnd, nullptr, g_inst, &state);
    if (!dialog) return state;
    DWORD reading = Persian() ? WS_EX_RTLREADING : 0;
    int y = 16;
    if (pickOnly && count > 1) {
        MakeLabel(dialog, Format(T(L"domainMany"), std::to_wstring(count)), S(20), S(y), S(680), S(36), g_font, true, true);
        y += 40;
    }
    if (!pickOnly) {
        MakeLabel(dialog, T(editing ? L"editDomainBody" : L"addDomainBody"), S(20), S(y), S(680), S(64), g_font, true, true);
        y += 72;
        MakeLabel(dialog, T(L"domainName"), S(20), S(y), S(680), S(22), g_font, true, false);
        y += 24;
        state.edit = CreateWindowExW(reading, L"EDIT", name.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
            S(20), S(y), S(680), S(32), dialog, reinterpret_cast<HMENU>(IDC_DOMAIN_EDIT), g_inst, nullptr);
        SendMessageW(state.edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
        if (editing) SendMessageW(state.edit, EM_SETSEL, 0, -1);
        y += 44;
    }
    state.search = CreateWindowExW(reading, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        S(20), S(y), S(500), S(32), dialog, reinterpret_cast<HMENU>(IDC_SEARCH), g_inst, nullptr);
    SendMessageW(state.search, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SetCue(state.search, T(L"searchAdapter"));
    MakeButton(dialog, IDC_REFRESH, T(L"btnRefresh"), S(532), S(y), S(168), S(32), kButton, g_font);
    y += 40;
    state.count = MakeLabel(dialog, L"", S(20), S(y), S(680), S(22), g_font, true, false);
    y += 26;
    state.list = MakeList(dialog, IDC_ADAPTER_LIST, S(20), S(y), S(680), S(280), false);
    AddAdapterColumns(state.list);
    StyleAdapterList(state.list);
    MakeButton(dialog, IDOK, T(L"btnConfirm"), S(520), S(height - 64), S(180), S(36), kBlue, g_font);
    MakeButton(dialog, IDCANCEL, T(L"btnCancel"), S(20), S(height - 64), S(140), S(36), kButton, g_font);
    state.adapters = CollectAdapters(true);
    PostMessageW(dialog, WM_FILL_ADAPTERS, 0, 0);
    SetFocus(state.edit ? state.edit : state.search);
    RunModal(dialog, g_hwnd);
    return state;
}

void ShowAdapterDialog() {
    PickState state;
    state.ids = SelectedIds();
    if (state.ids.empty()) { Info(T(L"selectFirst")); return; }
    DWORD extra = WS_EX_DLGMODALFRAME | (Persian() ? (WS_EX_LAYOUTRTL | WS_EX_RTLREADING) : 0);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0, 0, S(720), S(560)};
    AdjustWindowRectEx(&bounds, style, FALSE, extra);
    std::wstring title = T(L"adapterTitle");
    HWND dialog = CreateWindowExW(extra, L"KsAdapter", title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top, g_hwnd, nullptr, g_inst, &state);
    if (!dialog) return;
    DWORD reading = Persian() ? WS_EX_RTLREADING : 0;
    MakeLabel(dialog, T(L"adapterBody"), S(20), S(16), S(680), S(48), g_font, true, true);
    state.search = CreateWindowExW(reading, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        S(20), S(72), S(500), S(32), dialog, reinterpret_cast<HMENU>(IDC_SEARCH), g_inst, nullptr);
    SendMessageW(state.search, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SetCue(state.search, T(L"searchAdapter"));
    MakeButton(dialog, IDC_REFRESH, T(L"btnRefresh"), S(532), S(72), S(168), S(32), kButton, g_font);
    state.count = MakeLabel(dialog, L"", S(20), S(112), S(680), S(22), g_font, true, false);
    state.list = MakeList(dialog, IDC_ADAPTER_LIST, S(20), S(140), S(680), S(340), false);
    AddAdapterColumns(state.list);
    StyleAdapterList(state.list);
    std::wstring current;
    bool same = true;
    for (const auto& id : state.ids) {
        for (const auto& app : g_config.apps) {
            if (app.id != id) continue;
            if (current.empty()) current = app.adapter;
            else if (!IeEquals(current, app.adapter)) same = false;
        }
    }
    if (!same) current.clear();
    MakeButton(dialog, IDOK, T(L"btnConfirm"), S(520), S(496), S(180), S(36), kBlue, g_font);
    MakeButton(dialog, IDCANCEL, T(L"btnCancel"), S(20), S(496), S(140), S(36), kButton, g_font);
    state.chosen = current;
    state.adapters = CollectAdapters(true);
    PostMessageW(dialog, WM_FILL_ADAPTERS, 0, 0);
    SetFocus(state.search);
    RunModal(dialog, g_hwnd);
    if (!state.accepted) return;
    for (auto& app : g_config.apps) {
        for (const auto& id : state.ids) if (app.id == id) app.adapter = state.chosen;
    }
    SaveConfig();
    g_lastSignature.clear();
    g_nextSync = 0;
    if (!ApplyNow()) Warn(g_lastError);
}

void AddPicked(const std::vector<PickedApp>& rows) {
    std::vector<std::wstring> skipped;
    int duplicates = 0;
    std::vector<std::wstring> added;
    int fromFile = 0;
    std::wstring card;
    for (const auto& row : rows) if (row.fromFile) ++fromFile;
    for (const auto& row : rows) {
        if (row.path.empty()) continue;
        std::wstring reason = DeniedReason(row.path);
        if (!reason.empty()) {
            bool have = false;
            for (const auto& item : skipped) if (item == reason) have = true;
            if (!have) skipped.push_back(reason);
            continue;
        }
        std::wstring key = NormalizePath(row.path);
        bool exists = false;
        for (const auto& app : g_config.apps) {
            if (!app.path.empty() && NormalizePath(app.path) == key) exists = true;
        }
        if (exists) { ++duplicates; continue; }
        if (row.adapter.empty()) {
            std::wstring need = T(L"needAdapter");
            bool have = false;
            for (const auto& item : skipped) if (item == need) have = true;
            if (!have) skipped.push_back(need);
            continue;
        }
        AppEntry app;
        app.id = NewId();
        app.name = FriendlyName(row.path, row.name);
        app.path = FullPath(row.path);
        app.adapter = row.adapter;
        g_config.apps.push_back(app);
        added.push_back(app.path);
        card = row.adapter;
    }
    if (!added.empty()) {
        SaveConfig();
        g_lastSignature.clear();
        g_nextSync = 0;
        if (g_config.enabled) {
            if (!ApplyNow()) Warn(g_lastError);
        } else {
            RefreshList();
            UpdateView();
        }
    }
    if (!skipped.empty()) Warn(Join(skipped, L"\r\n"));
    else if (added.empty() && duplicates > 0) Info(T(L"alreadyListed"));
    if (added.size() == 1 && fromFile == 1) {
        std::vector<std::wstring> extra = ShowSiblings(added[0]);
        if (!extra.empty()) {
            std::vector<PickedApp> more;
            for (const auto& path : extra) more.push_back({FileNameNoExt(path), path, false, card});
            AddPicked(more);
        }
    }
}

void RemoveSelected() {
    std::vector<std::wstring> ids = SelectedIds();
    if (ids.empty()) { Info(T(L"selectFirst")); return; }
    std::vector<AppEntry> remain;
    std::vector<std::wstring> rules;
    for (const auto& app : g_config.apps) {
        bool drop = false;
        for (const auto& id : ids) if (id == app.id) drop = true;
        if (drop) {
            if (!app.ruleName.empty()) rules.push_back(app.ruleName);
        } else remain.push_back(app);
    }
    g_config.apps.swap(remain);
    SaveConfig();
    RefreshList();
    for (const auto& name : rules) RemoveRuleByName(name);
    g_lastSignature.clear();
    g_nextSync = 0;
    if (g_config.enabled) {
        if (!ApplyNow()) Warn(g_lastError);
    } else UpdateView();
}

void SetProtection(bool on) {
    if (on) {
        if (g_config.apps.empty()) { Info(T(L"needApp")); return; }
        bool missing = false;
        std::vector<std::wstring> names;
        for (const auto& app : g_config.apps) {
            if (!app.name.empty()) names.push_back(app.name);
            if (!app.path.empty() && app.adapter.empty()) missing = true;
        }
        if (missing) { Info(T(L"needAdapter")); return; }
        std::wstring preview;
        size_t shown = names.size() < 8 ? names.size() : 8;
        for (size_t i = 0; i < shown; ++i) {
            if (i) preview += Persian() ? L"، " : L", ";
            preview += names[i];
        }
        if (names.size() > 8) preview += Format(T(L"moreApps"), std::to_wstring(names.size() - 8));
        if (!Ask(g_hwnd, Format(T(L"askOn"), preview))) return;
    } else if (!Ask(g_hwnd, T(L"askOff"))) return;
    if (on && !IsAdmin()) {
        g_config.enabled = true;
        SaveConfig();
        ReleaseAppMutex();
        if (!RelaunchElevated(false, false)) {
            AcquireAppMutex();
            g_config.enabled = false;
            SaveConfig();
            Warn(T(L"uacFail"));
            UpdateView();
            return;
        }
        g_reallyExit = true;
        DestroyWindow(g_hwnd);
        return;
    }
    g_config.enabled = on;
    SaveConfig();
    g_lastSignature.clear();
    g_nextSync = 0;
    if (!ApplyNow()) Warn(g_lastError);
}

std::vector<std::wstring> SelectedDomainIds() {
    std::vector<std::wstring> ids;
    if (!g_domList) return ids;
    int index = -1;
    while ((index = ListView_GetNextItem(g_domList, index, LVNI_SELECTED)) != -1) {
        if (index >= 0 && index < static_cast<int>(g_domRowIds.size())) ids.push_back(g_domRowIds[index]);
    }
    return ids;
}

void SetDomainCheck(bool on) {
    if (!g_domains) return;
    g_uiLock = true;
    SendMessageW(g_domains, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    g_uiLock = false;
}

void SetDomainProtection(bool on) {
    if (on) {
        bool active = false;
        bool missing = false;
        std::vector<std::wstring> names;
        for (const auto& domain : g_config.domains) {
            if (!domain.enabled) continue;
            if (domain.adapter.empty()) missing = true;
            else {
                active = true;
                names.push_back(domain.name);
            }
        }
        if (!active || missing) {
            Info(missing ? T(L"needAdapter") : T(L"domainNeed"));
            SetDomainCheck(false);
            return;
        }
        std::wstring preview;
        size_t shown = names.size() < 8 ? names.size() : 8;
        for (size_t i = 0; i < shown; ++i) {
            if (i) preview += Persian() ? L"، " : L", ";
            preview += names[i];
        }
        if (names.size() > 8) preview += Format(T(L"moreApps"), std::to_wstring(names.size() - 8));
        if (!Ask(g_hwnd, Format(T(L"domainAskOn"), preview))) {
            SetDomainCheck(false);
            return;
        }
    } else if (!Ask(g_hwnd, T(L"domainAskOff"))) {
        SetDomainCheck(true);
        return;
    }
    if (on && !IsAdmin()) {
        g_config.domainsEnabled = true;
        SaveConfig();
        ReleaseAppMutex();
        if (!RelaunchElevated(false, false)) {
            AcquireAppMutex();
            g_config.domainsEnabled = false;
            SaveConfig();
            SetDomainCheck(false);
            Warn(T(L"uacFail"));
            UpdateView();
            return;
        }
        g_reallyExit = true;
        DestroyWindow(g_hwnd);
        return;
    }
    g_config.domainsEnabled = on;
    SaveConfig();
    PublishDomainWatch();
    g_lastSignature.clear();
    g_nextSync = 0;
    if (!ApplyNow()) Warn(g_lastError);
}

void AddDomain() {
    DomainState state = ShowDomainDialog(false, L"");
    if (!state.accepted) return;
    for (const auto& domain : g_config.domains) {
        if (IeEquals(domain.name, state.name)) {
            Info(T(L"domainDup"));
            return;
        }
    }
    DomainEntry domain;
    domain.id = NewId();
    domain.name = state.name;
    domain.adapter = state.adapter;
    domain.enabled = true;
    g_config.domains.push_back(domain);
    SaveConfig();
    PublishDomainWatch();
    g_lastSignature.clear();
    g_nextSync = 0;
    RefreshDomainList();
    if (g_config.domainsEnabled) {
        if (!ApplyNow()) Warn(g_lastError);
    } else UpdateView();
}

void RemoveDomains() {
    std::vector<std::wstring> ids = SelectedDomainIds();
    if (ids.empty()) { Info(T(L"selectDomain")); return; }
    std::vector<DomainEntry> remain;
    for (const auto& domain : g_config.domains) {
        bool drop = false;
        for (const auto& id : ids) if (id == domain.id) drop = true;
        if (!drop) remain.push_back(domain);
    }
    g_config.domains.swap(remain);
    SaveConfig();
    PublishDomainWatch();
    g_lastSignature.clear();
    g_nextSync = 0;
    RefreshDomainList();
    if (g_config.domainsEnabled) {
        if (!ApplyNow()) Warn(g_lastError);
    } else UpdateView();
}

void ChangeDomainAdapter() {
    std::vector<std::wstring> ids = SelectedDomainIds();
    if (ids.empty()) { Info(T(L"selectDomain")); return; }
    std::wstring current;
    bool have = false;
    bool same = true;
    for (const auto& domain : g_config.domains) {
        bool hit = false;
        for (const auto& id : ids) if (domain.id == id) hit = true;
        if (!hit) continue;
        if (!have) {
            current = domain.adapter;
            have = true;
        } else if (!IeEquals(current, domain.adapter)) same = false;
    }
    if (!same) current.clear();
    DomainState state = ShowDomainDialog(true, current, L"", false, static_cast<int>(ids.size()));
    if (!state.accepted) return;
    for (auto& domain : g_config.domains) {
        for (const auto& id : ids) if (domain.id == id) domain.adapter = state.adapter;
    }
    SaveConfig();
    PublishDomainWatch();
    g_lastSignature.clear();
    g_nextSync = 0;
    if (g_config.domainsEnabled) {
        if (!ApplyNow()) Warn(g_lastError);
    } else {
        RefreshDomainList();
        UpdateView();
    }
}

void EditDomain() {
    std::vector<std::wstring> ids = SelectedDomainIds();
    if (ids.empty()) { Info(T(L"selectDomain")); return; }
    if (ids.size() != 1) { Info(T(L"selectOneDomain")); return; }
    std::wstring id = ids[0];
    std::wstring name;
    std::wstring adapter;
    bool found = false;
    for (const auto& domain : g_config.domains) {
        if (domain.id != id) continue;
        name = domain.name;
        adapter = domain.adapter;
        found = true;
    }
    if (!found) return;
    DomainState state = ShowDomainDialog(false, adapter, name, true, 1);
    if (!state.accepted) return;
    for (const auto& domain : g_config.domains) {
        if (domain.id == id) continue;
        if (IeEquals(domain.name, state.name)) {
            Info(T(L"domainDup"));
            return;
        }
    }
    for (auto& domain : g_config.domains) {
        if (domain.id != id) continue;
        domain.name = state.name;
        domain.adapter = state.adapter;
    }
    SaveConfig();
    PublishDomainWatch();
    g_lastSignature.clear();
    g_nextSync = 0;
    RefreshDomainList();
    if (g_config.domainsEnabled) {
        if (!ApplyNow()) Warn(g_lastError);
    } else UpdateView();
}

void SwitchDomains() {
    std::vector<std::wstring> ids = SelectedDomainIds();
    if (ids.empty()) { Info(T(L"selectDomain")); return; }
    bool turnOn = false;
    for (const auto& domain : g_config.domains) {
        for (const auto& id : ids) if (domain.id == id && !domain.enabled) turnOn = true;
    }
    if (turnOn) {
        for (const auto& domain : g_config.domains) {
            for (const auto& id : ids) {
                if (domain.id == id && domain.adapter.empty()) {
                    Info(T(L"needAdapter"));
                    return;
                }
            }
        }
    }
    for (auto& domain : g_config.domains) {
        for (const auto& id : ids) if (domain.id == id) domain.enabled = turnOn;
    }
    SaveConfig();
    PublishDomainWatch();
    g_lastSignature.clear();
    g_nextSync = 0;
    RefreshDomainList();
    if (g_config.domainsEnabled) {
        if (!ApplyNow()) Warn(g_lastError);
    } else UpdateView();
}

void ClearImages() {
    g_icons.clear();
    if (g_images) {
        ImageList_Destroy(g_images);
        g_images = nullptr;
    }
}

struct PingFace {
    std::wstring name;
    std::wstring source;
    unsigned long addr = 0;
    unsigned long long luid = 0;
    unsigned prefix = 0;
    unsigned long gateway = 0;
};

struct PingHit {
    int index = 0;
    bool ok = false;
    unsigned rtt = 0;
};

struct PingSend {
    int index = 0;
    PingFace face;
};

struct PingJob {
    HWND hwnd = nullptr;
    std::shared_ptr<std::atomic<bool>> open;
    unsigned long dest = 0;
    std::vector<PingSend> faces;
};

struct PingState {
    HWND edit = nullptr;
    HWND list = nullptr;
    HWND go = nullptr;
    bool busy = false;
    std::vector<PingFace> faces;
    std::shared_ptr<std::atomic<bool>> open = std::make_shared<std::atomic<bool>>(true);
};

struct PingRouteBox {
    MIB_IPFORWARD_ROW2 row;
    unsigned char pad[256];
};

bool SameLan(unsigned long source, unsigned prefix, unsigned long dest) {
    if (prefix == 0 || prefix > 32) return false;
    unsigned long mask = prefix == 32 ? 0xFFFFFFFFu : (0xFFFFFFFFu << (32 - prefix));
    return (ntohl(source) & mask) == (ntohl(dest) & mask);
}

void FillPingRoute(MIB_IPFORWARD_ROW2& row, unsigned long long luid, unsigned long dest, unsigned long hop) {
    InitializeIpForwardEntry(&row);
    row.InterfaceLuid.Value = luid;
    row.Metric = 1;
    row.Protocol = static_cast<NL_ROUTE_PROTOCOL>(MIB_IPPROTO_NETMGMT);
    row.DestinationPrefix.Prefix.si_family = AF_INET;
    row.DestinationPrefix.Prefix.Ipv4.sin_family = AF_INET;
    row.DestinationPrefix.Prefix.Ipv4.sin_addr.s_addr = dest;
    row.DestinationPrefix.PrefixLength = 32;
    row.NextHop.si_family = AF_INET;
    row.NextHop.Ipv4.sin_family = AF_INET;
    row.NextHop.Ipv4.sin_addr.s_addr = hop;
}

bool AddPingRoute(unsigned long long luid, unsigned long dest, unsigned long hop) {
    PingRouteBox box{};
    FillPingRoute(box.row, luid, dest, hop);
    DWORD result = CreateIpForwardEntry2(&box.row);
    return result == NO_ERROR;
}

void RemovePingRoute(unsigned long long luid, unsigned long dest, unsigned long hop) {
    PingRouteBox box{};
    FillPingRoute(box.row, luid, dest, hop);
    DeleteIpForwardEntry2(&box.row);
}

std::vector<PingFace> UpFaces() {
    std::vector<PingFace> list;
    ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 24 * 1024;
    std::vector<unsigned char> buffer(size);
    ULONG result = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) return list;
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next) {
        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (adapter->OperStatus != IfOperStatusUp) continue;
        if (!adapter->FriendlyName || !adapter->FriendlyName[0]) continue;
        IN_ADDR chosen{};
        bool have = false;
        unsigned facePrefix = 0;
        for (auto* address = adapter->FirstUnicastAddress; address; address = address->Next) {
            if (!address->Address.lpSockaddr || address->Address.lpSockaddr->sa_family != AF_INET) continue;
            IN_ADDR ip = reinterpret_cast<sockaddr_in*>(address->Address.lpSockaddr)->sin_addr;
            unsigned long host = ntohl(ip.s_addr);
            if (host == 0 || (host >> 24) == 127 || (host >> 16) == 0xA9FE) continue;
            chosen = ip;
            have = true;
            facePrefix = address->OnLinkPrefixLength;
            if (facePrefix > 32) facePrefix = 32;
            break;
        }
        if (!have) continue;
        unsigned long gateway = 0;
        for (auto* gate = adapter->FirstGatewayAddress; gate; gate = gate->Next) {
            if (!gate->Address.lpSockaddr || gate->Address.lpSockaddr->sa_family != AF_INET) continue;
            unsigned long hop = reinterpret_cast<sockaddr_in*>(gate->Address.lpSockaddr)->sin_addr.s_addr;
            if (!hop) continue;
            gateway = hop;
            break;
        }
        wchar_t text[INET_ADDRSTRLEN]{};
        if (!InetNtopW(AF_INET, &chosen, text, INET_ADDRSTRLEN)) continue;
        bool seen = false;
        for (const auto& row : list) if (IeEquals(row.name, adapter->FriendlyName)) seen = true;
        if (seen) continue;
        PingFace face;
        face.name = adapter->FriendlyName;
        face.source = text;
        face.addr = chosen.s_addr;
        face.luid = adapter->Luid.Value;
        face.prefix = facePrefix;
        face.gateway = gateway;
        list.push_back(std::move(face));
    }
    return list;
}

bool TargetAddress(const std::wstring& text, unsigned long& dest, std::wstring& shown) {
    std::wstring name = NormalizeDomain(text);
    if (name.empty()) return false;
    IN_ADDR addr{};
    if (inet_pton(AF_INET, Utf8FromWide(name).c_str(), &addr) == 1) {
        dest = addr.s_addr;
        shown = name;
        return true;
    }
    ADDRINFOW hints{};
    hints.ai_family = AF_INET;
    ADDRINFOW* result = nullptr;
    if (GetAddrInfoW(name.c_str(), nullptr, &hints, &result) != 0 || !result) return false;
    dest = reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr.s_addr;
    wchar_t textIp[INET_ADDRSTRLEN]{};
    InetNtopW(AF_INET, &reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr, textIp, INET_ADDRSTRLEN);
    FreeAddrInfoW(result);
    shown = name + L" (" + textIp + L")";
    return dest != 0;
}

DWORD WINAPI PingThread(LPVOID param) {
    std::unique_ptr<PingJob> job(static_cast<PingJob*>(param));
    for (const auto& face : job->faces) {
        if (!job->open->load()) break;
        bool ok = false;
        unsigned rtt = 0;
        const PingFace& card = face.face;
        unsigned long hop = 0;
        if (!SameLan(card.addr, card.prefix, job->dest)) hop = card.gateway;
        bool added = card.luid != 0 && AddPingRoute(card.luid, job->dest, hop);
        HANDLE icmp = IcmpCreateFile();
        if (icmp != INVALID_HANDLE_VALUE) {
            unsigned char payload[32];
            std::memset(payload, 0x6b, sizeof(payload));
            IP_OPTION_INFORMATION opt{};
            opt.Ttl = 128;
            unsigned char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(payload) + 16]{};
            DWORD got = IcmpSendEcho2Ex(icmp, nullptr, nullptr, nullptr, card.addr, job->dest, payload, sizeof(payload), &opt, reply, sizeof(reply), 1500);
            if (got > 0) {
                auto* echo = reinterpret_cast<ICMP_ECHO_REPLY*>(reply);
                ok = echo->Status == IP_SUCCESS;
                rtt = echo->RoundTripTime;
            }
            IcmpCloseHandle(icmp);
        }
        if (added) RemovePingRoute(card.luid, job->dest, hop);
        if (!job->open->load()) break;
        auto* hit = new PingHit{face.index, ok, rtt};
        if (!PostMessageW(job->hwnd, WM_PING_HIT, 0, reinterpret_cast<LPARAM>(hit))) delete hit;
    }
    if (job->open->load()) PostMessageW(job->hwnd, WM_PING_DONE, 0, 0);
    return 0;
}

void FillPingList(PingState& state) {
    ListView_DeleteAllItems(state.list);
    state.faces = UpFaces();
    HWND list = state.list;
    const std::vector<PingFace>& faces = state.faces;
    for (int i = 0; i < static_cast<int>(faces.size()); ++i) {
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = i;
        item.pszText = const_cast<wchar_t*>(faces[i].name.c_str());
        item.lParam = static_cast<LPARAM>(faces[i].addr);
        ListView_InsertItem(list, &item);
        ListView_SetItemText(list, i, 1, const_cast<wchar_t*>(faces[i].source.c_str()));
        ListView_SetCheckState(list, i, TRUE);
    }
}

LRESULT CALLBACK PingProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<PingState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        state = static_cast<PingState*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) return Colorize(msg, wp, lp);
    if (msg == WM_DRAWITEM) { DrawButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp)); return TRUE; }
    if (msg == WM_ERASEBKGND) {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        FillRect(reinterpret_cast<HDC>(wp), &rect, g_brBg);
        return 1;
    }
    if (msg == WM_PING_HIT) {
        std::unique_ptr<PingHit> hit(reinterpret_cast<PingHit*>(lp));
        if (state && state->list && hit) {
            std::wstring text = hit->ok ? Format(T(L"pingMs"), std::to_wstring(hit->rtt)) : T(L"pingFail");
            ListView_SetItemText(state->list, hit->index, 2, const_cast<wchar_t*>(text.c_str()));
        }
        return 0;
    }
    if (msg == WM_PING_DONE) {
        if (state) {
            state->busy = false;
            if (state->go) EnableWindow(state->go, TRUE);
        }
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDC_PING_GO && state && !state->busy) {
        wchar_t typed[256]{};
        GetWindowTextW(state->edit, typed, 256);
        unsigned long dest = 0;
        std::wstring shown;
        if (!TargetAddress(typed, dest, shown)) {
            ShowMessage(hwnd, T(L"pingBad"), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        auto job = std::make_unique<PingJob>();
        job->hwnd = hwnd;
        job->open = state->open;
        job->dest = dest;
        int count = ListView_GetItemCount(state->list);
        for (int i = 0; i < count; ++i) {
            if (!ListView_GetCheckState(state->list, i)) {
                ListView_SetItemText(state->list, i, 2, const_cast<wchar_t*>(L""));
                continue;
            }
            if (static_cast<size_t>(i) >= state->faces.size()) continue;
            std::wstring wait = L"...";
            ListView_SetItemText(state->list, i, 2, const_cast<wchar_t*>(wait.c_str()));
            job->faces.push_back({i, state->faces[static_cast<size_t>(i)]});
        }
        if (job->faces.empty()) {
            ShowMessage(hwnd, count == 0 ? T(L"pingNone") : T(L"pingNeed"), MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        SetWindowTextW(hwnd, (T(L"pingTitle") + L"  " + shown).c_str());
        state->busy = true;
        EnableWindow(state->go, FALSE);
        PingJob* raw = job.release();
        HANDLE thread = CreateThread(nullptr, 0, PingThread, raw, 0, nullptr);
        if (thread) CloseHandle(thread);
        else {
            delete raw;
            state->busy = false;
            EnableWindow(state->go, TRUE);
        }
        return 0;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
    if (msg == WM_DESTROY) {
        if (state) state->open->store(false);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ShowPingDialog() {
    PingState state;
    DWORD extra = WS_EX_DLGMODALFRAME | (Persian() ? (WS_EX_LAYOUTRTL | WS_EX_RTLREADING) : 0);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0, 0, S(720), S(620)};
    AdjustWindowRectEx(&bounds, style, FALSE, extra);
    HWND dialog = CreateWindowExW(extra, L"KsPing", T(L"pingTitle").c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top, g_hwnd, nullptr, g_inst, &state);
    if (!dialog) return;
    DWORD reading = Persian() ? WS_EX_RTLREADING : 0;
    MakeLabel(dialog, T(L"pingBody"), S(20), S(16), S(680), S(52), g_font, true, true);
    MakeLabel(dialog, T(L"pingTarget"), S(20), S(72), S(680), S(22), g_font, true, false);
    state.edit = CreateWindowExW(reading, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        S(20), S(98), S(680), S(32), dialog, reinterpret_cast<HMENU>(IDC_PING_EDIT), g_inst, nullptr);
    SendMessageW(state.edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    state.list = MakeList(dialog, IDC_PING_LIST, S(20), S(146), S(680), S(380), true);
    AddColumn(state.list, T(L"colAdapter"), S(280));
    AddColumn(state.list, T(L"colAddress"), S(180));
    AddColumn(state.list, T(L"colResult"), S(180));
    FillPingList(state);
    state.go = MakeButton(dialog, IDC_PING_GO, T(L"pingGo"), S(520), S(546), S(180), S(36), kBlue, g_font);
    MakeButton(dialog, IDCANCEL, T(L"btnCancel"), S(20), S(546), S(140), S(36), kButton, g_font);
    if (ListView_GetItemCount(state.list) == 0) ShowMessage(dialog, T(L"pingNone"), MB_OK | MB_ICONINFORMATION);
    SetFocus(state.edit);
    RunModal(dialog, g_hwnd);
}

std::wstring TwoDigits(unsigned value) {
    std::wstring text = std::to_wstring(value);
    if (text.size() < 2) text = L"0" + text;
    return text;
}

std::wstring StampClock(const SYSTEMTIME& time) {
    return std::to_wstring(time.wYear) + L"/" + TwoDigits(time.wMonth) + L"/" + TwoDigits(time.wDay)
        + L"  " + TwoDigits(time.wHour) + L":" + TwoDigits(time.wMinute);
}

void ShowCtrl(HWND hwnd, bool on) {
    if (hwnd) ShowWindow(hwnd, on ? SW_SHOW : SW_HIDE);
}

void PaintPageButton(HWND hwnd, bool active) {
    if (!hwnd) return;
    SetPropW(hwnd, L"bg", reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(active ? kBlue : kButton)));
    InvalidateRect(hwnd, nullptr, TRUE);
}

ClockEntry* FindClock(const std::wstring& id) {
    for (auto& clock : g_config.clocks) if (clock.id == id) return &clock;
    return nullptr;
}

std::vector<std::wstring> SelectedClockIds() {
    std::vector<std::wstring> ids;
    if (!g_clockList) return ids;
    int index = -1;
    while ((index = ListView_GetNextItem(g_clockList, index, LVNI_SELECTED)) != -1) {
        if (index >= 0 && index < static_cast<int>(g_clockRowIds.size())) ids.push_back(g_clockRowIds[static_cast<size_t>(index)]);
    }
    return ids;
}

void RefreshClockNow() {
    if (!g_clockNow || g_clockFill) return;
    SYSTEMTIME local{};
    GetLocalTime(&local);
    std::wstring text = Format(T(L"clockNow"), StampClock(local));
    std::vector<std::wstring> ids = SelectedClockIds();
    const ClockEntry* clock = ids.empty() ? nullptr : FindClock(ids[0]);
    SYSTEMTIME zoneTime{};
    text += L"\r\n";
    if (clock && !clock->zone.empty() && ZoneLocalTime(clock->zone, &zoneTime)) {
        text += Format(T(L"clockNowZone"), StampClock(zoneTime), ZoneLabel(clock->zone));
    } else {
        text += T(L"clockNowPick");
    }
    SetWindowTextW(g_clockNow, text.c_str());
}

void RefreshClockList() {
    if (g_clockCaption) SetWindowTextW(g_clockCaption, Format(T(L"clockApps"), std::to_wstring(g_config.clocks.size())).c_str());
    if (!g_clockList) return;
    std::vector<std::wstring> keep = SelectedClockIds();
    g_clockFill = true;
    g_clockRowIds.clear();
    ListView_DeleteAllItems(g_clockList);
    int index = 0;
    for (const auto& clock : g_config.clocks) {
        std::wstring label = clock.name;
        if (!FileExists(clock.path)) label += L"  " + T(L"missingFile");
        std::wstring zone = ZoneLabel(clock.zone);
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_IMAGE;
        item.iItem = index;
        item.pszText = label.data();
        item.iImage = IconFor(clock.path);
        ListView_InsertItem(g_clockList, &item);
        ListView_SetItemText(g_clockList, index, 1, const_cast<wchar_t*>(zone.c_str()));
        ListView_SetItemText(g_clockList, index, 2, const_cast<wchar_t*>(clock.path.c_str()));
        bool hit = false;
        for (const auto& id : keep) if (id == clock.id) hit = true;
        if (hit) ListView_SetItemState(g_clockList, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        g_clockRowIds.push_back(clock.id);
        ++index;
    }
    g_clockFill = false;
    RefreshClockNow();
}

void ApplyPage() {
    bool clock = g_page == 1;
    ShowCtrl(g_panel, !clock);
    ShowCtrl(g_apps, !clock);
    ShowCtrl(g_list, !clock);
    ShowCtrl(g_add, !clock);
    ShowCtrl(g_removeBtn, !clock);
    ShowCtrl(g_adapterBtn, !clock);
    ShowCtrl(g_shortcut, !clock);
    ShowCtrl(g_domCaption, !clock);
    ShowCtrl(g_domains, !clock);
    ShowCtrl(g_domList, !clock);
    ShowCtrl(g_domSwitch, !clock);
    ShowCtrl(g_domAdapter, !clock);
    ShowCtrl(g_domEdit, !clock);
    ShowCtrl(g_domRemove, !clock);
    ShowCtrl(g_domAdd, !clock);
    ShowCtrl(g_ping, !clock);
    ShowCtrl(g_lan, !clock);
    ShowCtrl(g_start, !clock);
    ShowCtrl(g_toggle, !clock);
    ShowCtrl(g_hint, !clock);
    ShowCtrl(g_clockNow, clock);
    ShowCtrl(g_clockCaption, clock);
    ShowCtrl(g_clockList, clock);
    ShowCtrl(g_clockRun, clock);
    ShowCtrl(g_clockZone, clock);
    ShowCtrl(g_clockRemove, clock);
    ShowCtrl(g_clockAdd, clock);
    ShowCtrl(g_clockHint, clock);
    if (g_subtitle) SetWindowTextW(g_subtitle, T(clock ? L"clockSubtitle" : L"subtitle").c_str());
    PaintPageButton(g_pageNet, !clock);
    PaintPageButton(g_pageClock, clock);
    if (clock) RefreshClockNow();
}

bool ContainsText(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    return FindStringOrdinal(FIND_FROMSTART, hay.c_str(), -1, needle.c_str(), -1, TRUE) >= 0;
}

struct ZoneState {
    std::vector<ZoneChoice> all;
    std::vector<ZoneChoice> shown;
    std::wstring current;
    std::wstring chosen;
    bool accepted = false;
    HWND list = nullptr;
    HWND search = nullptr;
};

void FillZoneList(ZoneState* state, const std::wstring& query) {
    if (!state || !state->list) return;
    std::wstring keep = state->current;
    int selected = ListView_GetNextItem(state->list, -1, LVNI_SELECTED);
    if (selected >= 0 && selected < static_cast<int>(state->shown.size())) keep = state->shown[static_cast<size_t>(selected)].key;
    state->shown.clear();
    ListView_DeleteAllItems(state->list);
    int select = -1;
    for (const ZoneChoice& zone : state->all) {
        if (!ContainsText(zone.display, query) && !ContainsText(zone.key, query)) continue;
        state->shown.push_back(zone);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(state->shown.size()) - 1;
        item.pszText = const_cast<wchar_t*>(state->shown.back().display.c_str());
        ListView_InsertItem(state->list, &item);
        if (!keep.empty() && IeEquals(zone.key, keep)) select = item.iItem;
    }
    if (select >= 0) {
        ListView_SetItemState(state->list, select, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(state->list, select, FALSE);
    }
}

LRESULT CALLBACK ZoneProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<ZoneState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* created = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
        return 0;
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) return Colorize(msg, wp, lp);
    if (msg == WM_DRAWITEM) { DrawButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp)); return TRUE; }
    if (msg == WM_ERASEBKGND) {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        FillRect(reinterpret_cast<HDC>(wp), &rect, g_brBg);
        return 1;
    }
    if (msg == WM_COMMAND && state) {
        int id = LOWORD(wp);
        if (id == IDC_ZONE_SEARCH && HIWORD(wp) == EN_CHANGE) {
            wchar_t query[256];
            GetWindowTextW(state->search, query, 256);
            FillZoneList(state, query);
            return 0;
        }
        if (id == IDOK) {
            int index = ListView_GetNextItem(state->list, -1, LVNI_SELECTED);
            if (index < 0 || index >= static_cast<int>(state->shown.size())) {
                ShowMessage(hwnd, state->shown.empty() ? T(L"zoneNone") : T(L"zonePick"), MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            state->chosen = state->shown[static_cast<size_t>(index)].key;
            state->accepted = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDCANCEL) { DestroyWindow(hwnd); return 0; }
    }
    if (msg == WM_NOTIFY && state) {
        auto* note = reinterpret_cast<NMHDR*>(lp);
        if (note->idFrom == IDC_ZONE_LIST && note->code == NM_DBLCLK) {
            SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

std::wstring ShowZoneDialog(const std::wstring& current) {
    ZoneState state;
    state.all = TimeZones();
    state.current = current;
    DWORD extra = WS_EX_DLGMODALFRAME | (Persian() ? (WS_EX_LAYOUTRTL | WS_EX_RTLREADING) : 0);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0, 0, S(720), S(620)};
    AdjustWindowRectEx(&bounds, style, FALSE, extra);
    HWND dialog = CreateWindowExW(extra, L"KsZone", T(L"zoneTitle").c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
        bounds.right - bounds.left, bounds.bottom - bounds.top, g_hwnd, nullptr, g_inst, &state);
    if (!dialog) return L"";
    DWORD reading = Persian() ? WS_EX_RTLREADING : 0;
    MakeLabel(dialog, T(L"zoneBody"), S(20), S(16), S(680), S(48), g_font, true, true);
    MakeLabel(dialog, T(L"zoneSearch"), S(20), S(68), S(680), S(22), g_font, true, false);
    state.search = CreateWindowExW(reading, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
        S(20), S(94), S(680), S(30), dialog, reinterpret_cast<HMENU>(IDC_ZONE_SEARCH), g_inst, nullptr);
    SendMessageW(state.search, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    state.list = MakeList(dialog, IDC_ZONE_LIST, S(20), S(136), S(680), S(400), false);
    AddColumn(state.list, T(L"colZone"), S(640));
    FillZoneList(&state, L"");
    MakeButton(dialog, IDOK, T(L"btnConfirm"), S(500), S(552), S(200), S(36), kBlue, g_font);
    MakeButton(dialog, IDCANCEL, T(L"btnCancel"), S(20), S(552), S(140), S(36), kButton, g_font);
    if (state.all.empty()) ShowMessage(dialog, T(L"zoneNone"), MB_OK | MB_ICONINFORMATION);
    SetFocus(state.search);
    RunModal(dialog, g_hwnd);
    return state.accepted ? state.chosen : L"";
}

std::vector<std::wstring> PickClockFiles() {
    std::wstring filter = T(L"fileFilter");
    for (auto& ch : filter) if (ch == L'|') ch = L'\0';
    filter.push_back(L'\0');
    std::wstring title = T(L"fileTitle");
    std::wstring buffer(65536, L'\0');
    OPENFILENAMEW open{};
    open.lStructSize = sizeof(open);
    open.hwndOwner = g_hwnd;
    open.lpstrFilter = filter.c_str();
    open.lpstrFile = buffer.data();
    open.nMaxFile = static_cast<DWORD>(buffer.size());
    open.lpstrTitle = title.c_str();
    open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&open)) return {};
    std::vector<std::wstring> files;
    const wchar_t* cursor = buffer.c_str();
    std::wstring first = cursor;
    cursor += first.size() + 1;
    if (*cursor == 0) files.push_back(first);
    else {
        while (*cursor) {
            files.push_back(first + L"\\" + cursor);
            cursor += wcslen(cursor) + 1;
        }
    }
    return files;
}

void AddClockPrograms() {
    std::vector<std::wstring> files = PickClockFiles();
    if (files.empty()) return;
    std::vector<std::wstring> added;
    bool duplicate = false;
    for (const auto& file : files) {
        std::wstring resolved = ResolveUserPath(file);
        if (resolved.empty()) {
            Warn(Format(T(L"badFile"), file));
            continue;
        }
        std::wstring blocked = ClockBlockReason(resolved);
        if (!blocked.empty()) {
            Warn(blocked);
            continue;
        }
        bool exists = false;
        for (const auto& clock : g_config.clocks) if (IeEquals(FullPath(clock.path), FullPath(resolved))) exists = true;
        if (exists) {
            duplicate = true;
            continue;
        }
        ClockEntry clock;
        clock.id = NewId();
        clock.name = FriendlyName(resolved, FileNameNoExt(resolved));
        clock.path = resolved;
        g_config.clocks.push_back(clock);
        added.push_back(clock.id);
    }
    if (added.empty()) {
        if (duplicate) Info(T(L"clockDup"));
        return;
    }
    std::wstring zone = ShowZoneDialog(L"");
    if (!zone.empty()) {
        for (auto& clock : g_config.clocks) {
            for (const auto& id : added) if (clock.id == id) clock.zone = zone;
        }
    }
    SaveConfig();
    RefreshClockList();
}

void RemoveClocks() {
    std::vector<std::wstring> ids = SelectedClockIds();
    if (ids.empty()) {
        Info(T(L"clockNeed"));
        return;
    }
    std::vector<ClockEntry> remain;
    for (const auto& clock : g_config.clocks) {
        bool drop = false;
        for (const auto& id : ids) if (id == clock.id) drop = true;
        if (!drop) remain.push_back(clock);
    }
    g_config.clocks.swap(remain);
    SaveConfig();
    RefreshClockList();
}

void ChangeClockZone() {
    std::vector<std::wstring> ids = SelectedClockIds();
    if (ids.empty()) {
        Info(T(L"clockNeed"));
        return;
    }
    std::wstring current;
    if (ClockEntry* first = FindClock(ids[0])) current = first->zone;
    std::wstring zone = ShowZoneDialog(current);
    if (zone.empty()) return;
    for (const auto& id : ids) {
        if (ClockEntry* clock = FindClock(id)) clock->zone = zone;
    }
    SaveConfig();
    RefreshClockList();
}

void RunClocks(const std::vector<std::wstring>& ids) {
    if (ids.empty()) {
        Info(T(L"clockNeed"));
        return;
    }
    for (const auto& id : ids) {
        ClockEntry* clock = FindClock(id);
        if (!clock) continue;
        if (clock->zone.empty()) {
            Info(T(L"clockNeedZone"));
            return;
        }
        std::wstring blocked = ClockBlockReason(clock->path);
        if (!blocked.empty()) {
            Warn(blocked);
            return;
        }
        if (!FileExists(clock->path)) {
            Warn(T(L"clockMissing"));
            return;
        }
    }
    for (const auto& id : ids) {
        ClockEntry* clock = FindClock(id);
        if (!clock) continue;
        if (ClockAlreadyRunning(clock->path)) {
            Warn(Format(T(L"clockRunning"), clock->name));
            continue;
        }
        std::wstring error = LaunchWithZone(clock->path, clock->zone);
        if (!error.empty()) Warn(Format(T(L"clockRunFail"), error));
    }
}

void CreateControls(HWND hwnd) {
    ClearImages();
    DWORD reading = Persian() ? WS_EX_RTLREADING : 0;
    MakeLabel(hwnd, T(L"appTitle"), S(24), S(16), S(240), S(40), g_fontTitle, false, false);
    g_pageNet = MakeButton(hwnd, IDC_PAGE_NET, T(L"pageNet"), S(270), S(18), S(120), S(36), kButton, g_font);
    g_pageClock = MakeButton(hwnd, IDC_PAGE_CLOCK, T(L"pageClock"), S(398), S(18), S(120), S(36), kButton, g_font);
    MakeButton(hwnd, IDC_LANG, Persian() ? L"English" : L"فارسی", S(536), S(18), S(140), S(36), kButton, g_font);
    g_subtitle = MakeLabel(hwnd, T(L"subtitle"), S(24), S(58), S(652), S(52), g_font, true, true);
    g_panel = CreateWindowExW(0, L"KsPanel", L"", WS_CHILD | WS_VISIBLE, S(24), S(120), S(652), S(150), hwnd, nullptr, g_inst, nullptr);
    g_apps = MakeLabel(hwnd, Format(T(L"apps"), std::to_wstring(g_config.apps.size())), S(24), S(282), S(652), S(22), g_font, false, false);
    g_list = MakeList(hwnd, IDC_LIST, S(24), S(306), S(652), S(132), false);
    g_images = ImageList_Create(S(16), S(16), ILC_COLOR32, 8, 8);
    ListView_SetImageList(g_list, g_images, LVSIL_SMALL);
    AddColumn(g_list, T(L"colApp"), S(170));
    AddColumn(g_list, T(L"colAdapter"), S(180));
    AddColumn(g_list, T(L"colPath"), S(280));
    g_add = MakeButton(hwnd, IDC_ADD, T(L"btnAdd"), S(506), S(446), S(170), S(34), kBlue, g_font);
    g_removeBtn = MakeButton(hwnd, IDC_REMOVE, T(L"btnRemove"), S(396), S(446), S(100), S(34), kButton, g_font);
    g_adapterBtn = MakeButton(hwnd, IDC_ADAPTER, T(L"btnAdapter"), S(206), S(446), S(180), S(34), kButton, g_font);
    g_shortcut = MakeButton(hwnd, IDC_SHORTCUT, T(L"btnShortcut"), S(24), S(446), S(172), S(34), kButton, g_font);
    g_domCaption = MakeLabel(hwnd, Format(T(L"domains"), std::to_wstring(g_config.domains.size())), S(24), S(488), S(652), S(22), g_font, false, false);
    g_domains = MakeCheck(hwnd, IDC_DOMAINS, T(L"domainOn"), S(24), S(512), S(652), S(24));
    g_domList = MakeList(hwnd, IDC_DOM_LIST, S(24), S(540), S(652), S(108), false);
    AddColumn(g_domList, T(L"colDomain"), S(220));
    AddColumn(g_domList, T(L"colAdapter"), S(200));
    AddColumn(g_domList, T(L"colStatus"), S(210));
    g_domSwitch = MakeButton(hwnd, IDC_DOM_SWITCH, T(L"btnDomainSwitch"), S(24), S(656), S(300), S(34), kButton, g_font);
    g_domAdapter = MakeButton(hwnd, IDC_DOM_ADAPTER, T(L"btnAdapter"), S(336), S(656), S(340), S(34), kButton, g_font);
    g_domEdit = MakeButton(hwnd, IDC_DOM_EDIT, T(L"btnEditDomain"), S(24), S(696), S(200), S(34), kButton, g_font);
    g_domRemove = MakeButton(hwnd, IDC_DOM_REMOVE, T(L"btnRemove"), S(396), S(696), S(100), S(34), kButton, g_font);
    g_domAdd = MakeButton(hwnd, IDC_DOM_ADD, T(L"btnAddDomain"), S(506), S(696), S(170), S(34), kBlue, g_font);
    g_ping = MakeButton(hwnd, IDC_PING, T(L"btnPing"), S(24), S(738), S(652), S(34), kBlue, g_font);
    g_lan = MakeCheck(hwnd, IDC_LAN, T(L"lan"), S(24), S(782), S(652), S(24));
    g_start = MakeCheck(hwnd, IDC_START, T(L"startup"), S(24), S(808), S(652), S(24));
    g_toggle = MakeButton(hwnd, IDC_TOGGLE, T(L"btnOn"), S(24), S(838), S(652), S(46), kGreen, g_fontBold);
    g_hint = MakeLabel(hwnd, T(L"hint"), S(24), S(890), S(652), S(40), g_fontSmall, true, true);
    g_clockNow = MakeLabel(hwnd, L"", S(24), S(120), S(652), S(56), g_font, false, true);
    g_clockCaption = MakeLabel(hwnd, Format(T(L"clockApps"), std::to_wstring(g_config.clocks.size())), S(24), S(186), S(652), S(22), g_font, false, false);
    g_clockList = MakeList(hwnd, IDC_CLOCK_LIST, S(24), S(212), S(652), S(470), false);
    ListView_SetImageList(g_clockList, g_images, LVSIL_SMALL);
    AddColumn(g_clockList, T(L"colApp"), S(170));
    AddColumn(g_clockList, T(L"colZone"), S(230));
    AddColumn(g_clockList, T(L"colPath"), S(230));
    g_clockRun = MakeButton(hwnd, IDC_CLOCK_RUN, T(L"btnRun"), S(24), S(696), S(652), S(40), kBlue, g_fontBold);
    g_clockZone = MakeButton(hwnd, IDC_CLOCK_ZONE, T(L"btnZone"), S(24), S(746), S(250), S(34), kButton, g_font);
    g_clockRemove = MakeButton(hwnd, IDC_CLOCK_REMOVE, T(L"btnRemove"), S(286), S(746), S(150), S(34), kButton, g_font);
    g_clockAdd = MakeButton(hwnd, IDC_CLOCK_ADD, T(L"btnAdd"), S(448), S(746), S(228), S(34), kBlue, g_font);
    g_clockHint = MakeLabel(hwnd, T(L"clockHint"), S(24), S(792), S(652), S(130), g_fontSmall, true, true);
    SetChecks();
    RefreshList();
    RefreshDomainList();
    RefreshClockList();
    ApplyPage();
    (void)reading;
}

void HideToTray() {
    ShowWindow(g_hwnd, SW_HIDE);
    LONG_PTR extra = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, (extra | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW);
    if (!g_toldTray) {
        g_toldTray = true;
        g_nid.uFlags = NIF_INFO;
        wcsncpy_s(g_nid.szInfoTitle, T(L"appTitle").c_str(), _TRUNCATE);
        wcsncpy_s(g_nid.szInfo, T(L"trayStill").c_str(), _TRUNCATE);
        g_nid.dwInfoFlags = NIIF_INFO;
        if (g_tray) Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
}

void ShowMainWindow() {
    LONG_PTR extra = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    extra &= ~WS_EX_TOOLWINDOW;
    extra |= WS_EX_APPWINDOW;
    extra &= ~(WS_EX_LAYOUTRTL | WS_EX_RTLREADING | WS_EX_LTRREADING);
    if (Persian()) extra |= WS_EX_LAYOUTRTL | WS_EX_RTLREADING;
    SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, extra);
    ShowWindow(g_hwnd, SW_SHOW);
    ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
}

bool g_fitting = false;
HMONITOR g_monitor = nullptr;

void AdjustForDpi(RECT* bounds, DWORD style, DWORD extra, UINT dpi) {
    auto fn = reinterpret_cast<BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT)>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (fn) fn(bounds, style, FALSE, extra, dpi);
    else AdjustWindowRectEx(bounds, style, FALSE, extra);
}

int DpiOfWindow(HWND hwnd) {
    auto fn = reinterpret_cast<UINT (WINAPI*)(HWND)>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (fn && hwnd) {
        UINT dpi = fn(hwnd);
        if (dpi >= 72) return static_cast<int>(dpi);
    }
    return g_dpi > 0 ? g_dpi : 96;
}

int ChooseDpi(int dpi, const RECT& work, DWORD style, DWORD extra) {
    if (dpi < 72) dpi = 72;
    int availW = work.right - work.left;
    int availH = work.bottom - work.top;
    if (availW < 320 || availH < 240) return dpi;
    for (int guard = 0; guard < 8; ++guard) {
        RECT bounds{0, 0, MulDiv(700, dpi, 96), MulDiv(950, dpi, 96)};
        AdjustForDpi(&bounds, style, extra, static_cast<UINT>(dpi));
        int width = bounds.right - bounds.left;
        int height = bounds.bottom - bounds.top;
        if (width <= availW && height <= availH) return dpi;
        int byW = width > 0 ? MulDiv(dpi, availW, width) : dpi;
        int byH = height > 0 ? MulDiv(dpi, availH, height) : dpi;
        int next = byW < byH ? byW : byH;
        if (next >= dpi) next = dpi - 4;
        if (next < 72) return 72;
        dpi = next;
    }
    return dpi < 72 ? 72 : dpi;
}

void RecreateFonts() {
    if (g_font) DeleteObject(g_font);
    if (g_fontSmall) DeleteObject(g_fontSmall);
    if (g_fontBold) DeleteObject(g_fontBold);
    if (g_fontTitle) DeleteObject(g_fontTitle);
    g_font = MakeFont(10, FW_NORMAL);
    g_fontSmall = MakeFont(9, FW_NORMAL);
    g_fontBold = MakeFont(16, FW_BOLD);
    g_fontTitle = MakeFont(20, FW_BOLD);
}

void RebuildUi() {
    LONG_PTR extra = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    extra &= ~(WS_EX_LAYOUTRTL | WS_EX_RTLREADING | WS_EX_LTRREADING);
    if (Persian()) extra |= WS_EX_LAYOUTRTL | WS_EX_RTLREADING;
    else extra |= WS_EX_LTRREADING;
    SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, extra);
    SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    while (HWND child = GetWindow(g_hwnd, GW_CHILD)) DestroyWindow(child);
    g_panel = g_list = g_domList = g_domains = g_domCaption = g_toggle = g_lan = g_start = g_apps = nullptr;
    g_subtitle = g_hint = g_add = g_removeBtn = g_adapterBtn = g_shortcut = nullptr;
    g_domSwitch = g_domAdapter = g_domEdit = g_domRemove = g_domAdd = g_ping = nullptr;
    g_pageNet = g_pageClock = g_clockNow = g_clockCaption = g_clockList = nullptr;
    g_clockRun = g_clockZone = g_clockRemove = g_clockAdd = g_clockHint = nullptr;
    CreateControls(g_hwnd);
    FillMenu();
    UpdateView();
}

void FitToMonitor(HWND hwnd, int dpiHint) {
    if (g_fitting || !hwnd || !IsWindow(hwnd)) return;
    if (IsIconic(hwnd) || !IsWindowVisible(hwnd)) return;
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return;
    g_fitting = true;
    g_monitor = monitor;
    DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    DWORD extra = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    int dpi = dpiHint > 0 ? dpiHint : DpiOfWindow(hwnd);
    int fitted = ChooseDpi(dpi, info.rcWork, style, extra);
    if (fitted != g_dpi) {
        g_dpi = fitted;
        RecreateFonts();
        RebuildUi();
    }
    RECT bounds{0, 0, S(700), S(950)};
    AdjustForDpi(&bounds, style, extra, static_cast<UINT>(g_dpi));
    int width = bounds.right - bounds.left;
    int height = bounds.bottom - bounds.top;
    RECT now{};
    GetWindowRect(hwnd, &now);
    int x = now.left;
    int y = now.top;
    if (x < info.rcWork.left) x = info.rcWork.left;
    if (y < info.rcWork.top) y = info.rcWork.top;
    if (x + width > info.rcWork.right) x = info.rcWork.right - width;
    if (y + height > info.rcWork.bottom) y = info.rcWork.bottom - height;
    if (x < info.rcWork.left) x = info.rcWork.left;
    if (y < info.rcWork.top) y = info.rcWork.top;
    int haveW = now.right - now.left;
    int haveH = now.bottom - now.top;
    if (x != now.left || y != now.top || width != haveW || height != haveH) {
        SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    g_fitting = false;
}

LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TRAY) {
        UINT code = LOWORD(lp);
        if (code == WM_LBUTTONDBLCLK || code == WM_LBUTTONUP || code == NIN_SELECT) ShowMainWindow();
        else if (code == WM_RBUTTONUP || code == WM_CONTEXTMENU) {
            POINT point{};
            GetCursorPos(&point);
            SetForegroundWindow(hwnd);
            TrackPopupMenu(g_menu, TPM_RIGHTBUTTON | (Persian() ? TPM_LAYOUTRTL : 0), point.x, point.y, 0, hwnd, nullptr);
            PostMessageW(hwnd, WM_NULL, 0, 0);
        }
        return 0;
    }
    switch (msg) {
    case WM_CREATE:
        CreateControls(hwnd);
        return 0;
    case WM_DRAWITEM:
        DrawButton(reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return Colorize(msg, wp, lp);
    case WM_ERASEBKGND: {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        FillRect(reinterpret_cast<HDC>(wp), &rect, g_brBg);
        return 1;
    }
    case WM_APP_TICK:
    case WM_TIMER:
        Tick();
        return 0;
    case WM_APP_DOMAIN:
        if (SyncInProgress()) {
            NoteSyncRetry();
            return 0;
        }
        SetWorkerSync(true);
        try {
            PublishDomainWatch();
            RefreshPlan();
            std::wstring signature = RuleSignature(g_plan);
            if (signature != g_lastSignature) {
                NoteWork(T(L"workFirewall"));
                SyncRules(&g_plan);
            }
            NoteDomainApplied();
        } catch (const KsError& error) {
            Log(error.message);
            g_lastError = error.message;
            UpdateView();
        }
        SetWorkerSync(false);
        if (g_lastError.empty()) UpdateView();
        return g_lastError.empty() ? 1 : 0;
    case WM_APP_REBUILD:
        RebuildUi();
        return 0;
    case WM_DPICHANGED:
        FitToMonitor(hwnd, LOWORD(wp));
        return 0;
    case WM_EXITSIZEMOVE:
    case WM_DISPLAYCHANGE:
        FitToMonitor(hwnd, 0);
        return 0;
    case WM_WINDOWPOSCHANGED: {
        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (monitor && monitor != g_monitor) FitToMonitor(hwnd, 0);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDC_LANG || id == IDM_LANG) {
            g_config.language = Persian() ? L"en" : L"fa";
            SaveConfig();
            PostMessageW(hwnd, WM_APP_REBUILD, 0, 0);
            return 0;
        }
        if (id == IDC_ADD) {
            SetCursor(LoadCursor(nullptr, IDC_WAIT));
            std::vector<PickedApp> running = RunningApps();
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            std::vector<PickedApp> picks = ShowAddDialog(running);
            if (picks.empty()) {
                if (g_addAccepted) Info(T(L"noneSelected"));
                return 0;
            }
            AddPicked(picks);
            return 0;
        }
        if (id == IDC_REMOVE) { RemoveSelected(); return 0; }
        if (id == IDC_ADAPTER) { ShowAdapterDialog(); return 0; }
        if (id == IDC_SHORTCUT) {
            try { CreateDesktopShortcut(false); Info(T(L"shortcutDone")); }
            catch (const KsError& error) { Warn(error.message); }
            return 0;
        }
        if (id == IDC_TOGGLE || id == IDM_TOGGLE) { SetProtection(!g_config.enabled); return 0; }
        if (id == IDC_DOMAINS && !g_uiLock) { SetDomainProtection(SendMessageW(g_domains, BM_GETCHECK, 0, 0) == BST_CHECKED); return 0; }
        if (id == IDC_DOM_ADD) { AddDomain(); return 0; }
        if (id == IDC_DOM_EDIT) { EditDomain(); return 0; }
        if (id == IDC_DOM_REMOVE) { RemoveDomains(); return 0; }
        if (id == IDC_DOM_ADAPTER) { ChangeDomainAdapter(); return 0; }
        if (id == IDC_DOM_SWITCH) { SwitchDomains(); return 0; }
        if (id == IDC_PING) { ShowPingDialog(); return 0; }
        if (id == IDC_PAGE_NET) { g_page = 0; ApplyPage(); return 0; }
        if (id == IDC_PAGE_CLOCK) { g_page = 1; ApplyPage(); return 0; }
        if (id == IDC_CLOCK_ADD) { AddClockPrograms(); return 0; }
        if (id == IDC_CLOCK_REMOVE) { RemoveClocks(); return 0; }
        if (id == IDC_CLOCK_ZONE) { ChangeClockZone(); return 0; }
        if (id == IDC_CLOCK_RUN) { RunClocks(SelectedClockIds()); return 0; }
        if (id == IDM_OPEN) { ShowMainWindow(); return 0; }
        if (id == IDM_EXIT) { g_reallyExit = true; DestroyWindow(hwnd); return 0; }
        if (id == IDM_EXITOFF) {
            g_config.enabled = false;
            SaveConfig();
            g_lastSignature.clear();
            if (!ApplyNow()) Warn(g_lastError);
            g_reallyExit = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDC_LAN && !g_uiLock) {
            g_config.allowLan = SendMessageW(g_lan, BM_GETCHECK, 0, 0) == BST_CHECKED;
            SaveConfig();
            g_lastSignature.clear();
            g_nextSync = 0;
            if (!ApplyNow()) Warn(g_lastError);
            return 0;
        }
        if (id == IDC_START && !g_uiLock) {
            bool want = SendMessageW(g_start, BM_GETCHECK, 0, 0) == BST_CHECKED;
            g_config.startWithWindows = want;
            SaveConfig();
            if (!IsAdmin()) return 0;
            try {
                if (want) RegisterStartup();
                else UnregisterStartup();
            } catch (const KsError& error) {
                g_uiLock = true;
                g_config.startWithWindows = !want;
                SendMessageW(g_start, BM_SETCHECK, g_config.startWithWindows ? BST_CHECKED : BST_UNCHECKED, 0);
                g_uiLock = false;
                SaveConfig();
                Warn(Format(T(L"autoStartFail"), error.message));
            }
            return 0;
        }
        return 0;
    }
    case WM_NOTIFY: {
        auto* note = reinterpret_cast<NMHDR*>(lp);
        if (note->idFrom == IDC_LIST && note->code == LVN_KEYDOWN) {
            auto* key = reinterpret_cast<NMLVKEYDOWN*>(lp);
            if (key->wVKey == VK_DELETE) RemoveSelected();
        }
        if (note->idFrom == IDC_DOM_LIST && note->code == LVN_KEYDOWN) {
            auto* key = reinterpret_cast<NMLVKEYDOWN*>(lp);
            if (key->wVKey == VK_DELETE) RemoveDomains();
        }
        if (note->idFrom == IDC_DOM_LIST && note->code == NM_DBLCLK) {
            EditDomain();
            return 0;
        }
        if (note->idFrom == IDC_CLOCK_LIST && note->code == LVN_KEYDOWN) {
            auto* key = reinterpret_cast<NMLVKEYDOWN*>(lp);
            if (key->wVKey == VK_DELETE) RemoveClocks();
        }
        if (note->idFrom == IDC_CLOCK_LIST && note->code == NM_DBLCLK) {
            RunClocks(SelectedClockIds());
            return 0;
        }
        if (note->idFrom == IDC_CLOCK_LIST && note->code == LVN_ITEMCHANGED && !g_clockFill) {
            RefreshClockNow();
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        if (!g_reallyExit) { HideToTray(); return 0; }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        ShutdownDomainMonitor();
        ClearDomainNetwork();
        KillTimer(hwnd, 1);
        if (g_tray) {
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            g_tray = false;
        }
        ClearImages();
        if (g_icon) { DestroyIcon(g_icon); g_icon = nullptr; }
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

}  // namespace

static DWORD g_uiThread = 0;

void NoteWork(const std::wstring& text) {
    if (g_uiThread != 0 && GetCurrentThreadId() != g_uiThread) {
        Log(text);
        return;
    }
    ShowWork(text);
}

void KeepUiAlive() {
    if (g_uiThread != 0 && GetCurrentThreadId() != g_uiThread) return;
    PumpUi();
}

static void RegisterOnce(const wchar_t* name, WNDPROC proc, HBRUSH brush) {
    WNDCLASSW cls{};
    cls.lpfnWndProc = proc;
    cls.hInstance = g_inst;
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    cls.hbrBackground = brush;
    cls.lpszClassName = name;
    RegisterClassW(&cls);
}

void RunUi(bool startInTray) {
    g_uiThread = GetCurrentThreadId();
    auto dpiOf = reinterpret_cast<UINT (WINAPI*)()>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem"));
    g_dpi = dpiOf ? static_cast<int>(dpiOf()) : 96;
    if (g_dpi < 96) g_dpi = 96;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int avail = work.bottom - work.top - 64;
    int want = MulDiv(910, g_dpi, 96);
    if (avail > 0 && want > avail) {
        g_dpi = g_dpi * avail / want;
        if (g_dpi < 72) g_dpi = 72;
    }
    g_font = MakeFont(10, FW_NORMAL);
    g_fontSmall = MakeFont(9, FW_NORMAL);
    g_fontBold = MakeFont(16, FW_BOLD);
    g_fontTitle = MakeFont(20, FW_BOLD);
    g_brBg = CreateSolidBrush(kBg);
    g_brCard = CreateSolidBrush(kCard);
    g_brPanel = CreateSolidBrush(kCard);
    RegisterOnce(L"KsPanel", PanelProc, nullptr);
    RegisterOnce(L"KsMain", MainProc, g_brBg);
    RegisterOnce(L"KsAdd", AddProc, g_brBg);
    RegisterOnce(L"KsSibling", SiblingProc, g_brBg);
    RegisterOnce(L"KsAdapter", AdapterProc, g_brBg);
    RegisterOnce(L"KsDomain", DomainProc, g_brBg);
    RegisterOnce(L"KsPing", PingProc, g_brBg);
    RegisterOnce(L"KsZone", ZoneProc, g_brBg);
    DWORD extra = WS_EX_APPWINDOW | (Persian() ? (WS_EX_LAYOUTRTL | WS_EX_RTLREADING) : 0);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT bounds{0, 0, S(700), S(950)};
    AdjustWindowRectEx(&bounds, style, FALSE, extra);
    int width = bounds.right - bounds.left;
    int height = bounds.bottom - bounds.top;
    int x = work.left + ((work.right - work.left) - width) / 2;
    int y = work.top + ((work.bottom - work.top) - height) / 2;
    g_hwnd = CreateWindowExW(extra, L"KsMain", L"KillSwitch", style, x, y, width, height, nullptr, nullptr, g_inst, nullptr);
    SetDomainSyncWindow(g_hwnd);
    FillMenu();
    SetTrayIcon(kMuted);
    EnsureTray();
    UpdateView();
    if (startInTray) HideToTray();
    else {
        ShowWindow(g_hwnd, SW_SHOW);
        FitToMonitor(g_hwnd, 0);
    }
    SetTimer(g_hwnd, 1, 2000, nullptr);
    PostMessageW(g_hwnd, WM_APP_TICK, 0, 0);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_font) DeleteObject(g_font);
    if (g_fontSmall) DeleteObject(g_fontSmall);
    if (g_fontBold) DeleteObject(g_fontBold);
    if (g_fontTitle) DeleteObject(g_fontTitle);
    if (g_brBg) DeleteObject(g_brBg);
    if (g_brCard) DeleteObject(g_brCard);
    if (g_brPanel) DeleteObject(g_brPanel);
}

static void PumpOnce() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static LRESULT CALLBACK WaitProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint{};
        HDC hdc = BeginPaint(hwnd, &paint);
        RECT rect{};
        GetClientRect(hwnd, &rect);
        HBRUSH brush = CreateSolidBrush(RGB(28, 31, 42));
        FillRect(hdc, &rect, brush);
        DeleteObject(brush);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(244, 246, 251));
        DrawTextW(hdc, g_waitText.c_str(), -1, &rect, DT_CENTER | DT_VCENTER | DT_WORDBREAK | (Persian() ? DT_RTLREADING : 0));
        EndPaint(hwnd, &paint);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void RunEmergency() {
    g_waitText = T(L"emergencyWait");
    WNDCLASSW cls{};
    cls.lpfnWndProc = WaitProc;
    cls.hInstance = g_inst;
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    cls.lpszClassName = L"KsWait";
    RegisterClassW(&cls);
    HWND wait = CreateWindowExW(WS_EX_TOPMOST | (Persian() ? WS_EX_LAYOUTRTL : 0), L"KsWait", L"KillSwitch",
        WS_POPUP | WS_CAPTION, CW_USEDEFAULT, CW_USEDEFAULT, 460, 140, nullptr, nullptr, g_inst, nullptr);
    ShowWindow(wait, SW_SHOW);
    UpdateWindow(wait);
    PumpOnce();
    wchar_t appdata[MAX_PATH]{};
    wchar_t programData[MAX_PATH]{};
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    GetEnvironmentVariableW(L"ProgramData", programData, MAX_PATH);
    ForceRootOff(std::wstring(appdata) + L"\\KillSwitch");
    if (programData[0]) ForceRootOff(std::wstring(programData) + L"\\KillSwitch");
    bool running = !AcquireAppMutex();
    if (running) {
        g_waitText = T(L"emergencyWaitApp");
        InvalidateRect(wait, nullptr, TRUE);
        UpdateWindow(wait);
        for (int i = 0; i < 30; ++i) { Sleep(100); PumpOnce(); }
    }
    int removed = 0;
    try { removed = ClearFirewall(); }
    catch (const KsError& error) { Log(error.message); }
    try { ClearDomainNetwork(); }
    catch (const KsError& error) { Log(error.message); }
    ForceRootOff(std::wstring(appdata) + L"\\KillSwitch");
    if (!running) ReleaseAppMutex();
    DestroyWindow(wait);
    UINT flags = MB_OK | MB_ICONINFORMATION;
    if (Persian()) flags |= MB_RTLREADING | MB_RIGHT;
    std::wstring text = Format(T(L"emergencyDone"), std::to_wstring(removed));
    std::wstring title = T(L"appTitle");
    MessageBoxW(nullptr, text.c_str(), title.c_str(), flags);
}
