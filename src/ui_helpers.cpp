#include "ui_helpers.h"

#include <commdlg.h>
#include <shobjidl.h>

namespace videox {

int GetWindowDpiSafe(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static auto pGetDpiForWindow = reinterpret_cast<GetDpiForWindowFn>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    if (pGetDpiForWindow && hwnd) {
        UINT d = pGetDpiForWindow(hwnd);
        if (d >= 72 && d <= 480) return static_cast<int>(d);
    }
    HDC hdc = GetDC(hwnd);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return (dpi >= 72) ? dpi : 96;
}

void UiTheme::Init(int windowDpi) {
    Destroy();
    dpi = (windowDpi >= 72) ? windowDpi : 96;

    auto makeFont = [&](int ptSize, int weight, const wchar_t* face) -> HFONT {
        int height = -MulDiv(ptSize, dpi, 72);
        return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };

    fontNormal    = makeFont(9, FW_NORMAL, L"Segoe UI");
    fontBold      = makeFont(9, FW_SEMIBOLD, L"Segoe UI");
    fontTitle     = makeFont(14, FW_BOLD, L"Segoe UI");
    fontSubtitle  = makeFont(9, FW_NORMAL, L"Segoe UI");
    fontCardTitle = makeFont(11, FW_BOLD, L"Segoe UI");
    fontSmall     = makeFont(8, FW_NORMAL, L"Segoe UI");
    fontMono      = makeFont(8, FW_NORMAL, L"Consolas");

    brBg     = CreateSolidBrush(colBg);
    brCard   = CreateSolidBrush(colCard);
    brInfoBg = CreateSolidBrush(colInfoBg);
}

void UiTheme::Destroy() {
    auto delObj = [](auto& h) {
        if (h) { DeleteObject(h); h = nullptr; }
    };
    delObj(fontNormal);
    delObj(fontBold);
    delObj(fontTitle);
    delObj(fontSubtitle);
    delObj(fontCardTitle);
    delObj(fontSmall);
    delObj(fontMono);
    delObj(brBg);
    delObj(brCard);
    delObj(brInfoBg);
}

void CenterWindowOnWorkArea(HWND hwnd, int offsetX, int offsetY) {
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    }

    int x = work.left + ((work.right - work.left) - w) / 2 + offsetX;
    int y = work.top  + ((work.bottom - work.top) - h) / 2 + offsetY;
    x = std::clamp(x, static_cast<int>(work.left + 10), std::max(static_cast<int>(work.left + 10), static_cast<int>(work.right - w - 10)));
    y = std::clamp(y, static_cast<int>(work.top + 10),  std::max(static_cast<int>(work.top + 10),  static_cast<int>(work.bottom - h - 10)));

    SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void DrawVectorIcon(HDC hdc, const RECT& rc, VectorIconKind kind, int dpi) {
    int cx = (rc.left + rc.right) / 2;
    int cy = (rc.top + rc.bottom) / 2;
    int sz = std::min(rc.right - rc.left, rc.bottom - rc.top);
    auto sc = [&](int v) { return MulDiv(v, sz, 48); };
    int stroke = std::max(2, MulDiv(2, dpi, 96));

    HBRUSH hWhiteBr = CreateSolidBrush(RGB(255, 255, 255));
    HPEN hWhitePen  = CreatePen(PS_SOLID, stroke, RGB(255, 255, 255));
    HPEN hNullPen   = CreatePen(PS_NULL, 0, 0);
    HGDIOBJ oldBr   = SelectObject(hdc, hWhiteBr);
    HGDIOBJ oldPen  = SelectObject(hdc, hNullPen);

    switch (kind) {
        case VectorIconKind::AppPlay: {
            POINT pts[3] = {
                {cx - sc(7), cy - sc(11)},
                {cx - sc(7), cy + sc(11)},
                {cx + sc(11), cy}
            };
            Polygon(hdc, pts, 3);
            break;
        }
        case VectorIconKind::Split: {
            // Left and right film segments separated by a crisp vertical cut line
            int r = sc(4);
            RoundRect(hdc, cx - sc(15), cy - sc(9), cx - sc(3), cy + sc(9), r, r);
            RoundRect(hdc, cx + sc(3), cy - sc(9), cx + sc(15), cy + sc(9), r, r);
            SelectObject(hdc, hWhitePen);
            MoveToEx(hdc, cx, cy - sc(14), nullptr);
            LineTo(hdc, cx, cy + sc(14));
            break;
        }
        case VectorIconKind::Merge: {
            // Two source bars flowing into one unified bar
            int r = sc(3);
            RoundRect(hdc, cx - sc(15), cy - sc(11), cx - sc(3), cy - sc(3), r, r);
            RoundRect(hdc, cx - sc(15), cy + sc(3), cx - sc(3), cy + sc(11), r, r);
            RoundRect(hdc, cx + sc(3), cy - sc(7), cx + sc(15), cy + sc(7), r, r);
            SelectObject(hdc, hWhitePen);
            MoveToEx(hdc, cx - sc(3), cy - sc(7), nullptr);
            LineTo(hdc, cx + sc(3), cy);
            MoveToEx(hdc, cx - sc(3), cy + sc(7), nullptr);
            LineTo(hdc, cx + sc(3), cy);
            break;
        }
        case VectorIconKind::Convert: {
            // Two opposed horizontal arrows representing format conversion
            SelectObject(hdc, hWhitePen);
            // Top arrow ->
            MoveToEx(hdc, cx - sc(12), cy - sc(6), nullptr);
            LineTo(hdc, cx + sc(10), cy - sc(6));
            MoveToEx(hdc, cx + sc(4), cy - sc(11), nullptr);
            LineTo(hdc, cx + sc(11), cy - sc(6));
            LineTo(hdc, cx + sc(4), cy - sc(1));
            // Bottom arrow <-
            MoveToEx(hdc, cx + sc(12), cy + sc(6), nullptr);
            LineTo(hdc, cx - sc(10), cy + sc(6));
            MoveToEx(hdc, cx - sc(4), cy + sc(1), nullptr);
            LineTo(hdc, cx - sc(11), cy + sc(6));
            LineTo(hdc, cx - sc(4), cy + sc(11));
            break;
        }
        case VectorIconKind::Enhance: {
            // Crisp 4-point main sparkle + smaller upper-right accent star
            int mx = cx - sc(2), my = cy + sc(2);
            POINT mainStar[8] = {
                {mx,          my - sc(13)},
                {mx + sc(3),  my - sc(3)},
                {mx + sc(13), my},
                {mx + sc(3),  my + sc(3)},
                {mx,          my + sc(13)},
                {mx - sc(3),  my + sc(3)},
                {mx - sc(13), my},
                {mx - sc(3),  my - sc(3)}
            };
            Polygon(hdc, mainStar, 8);

            int sx = cx + sc(10), sy = cy - sc(10);
            POINT smallStar[8] = {
                {sx,         sy - sc(5)},
                {sx + sc(2), sy - sc(2)},
                {sx + sc(5), sy},
                {sx + sc(2), sy + sc(2)},
                {sx,         sy + sc(5)},
                {sx - sc(2), sy + sc(2)},
                {sx - sc(5), sy},
                {sx - sc(2), sy - sc(2)}
            };
            Polygon(hdc, smallStar, 8);
            break;
        }
    }

    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hWhiteBr);
    DeleteObject(hWhitePen);
    DeleteObject(hNullPen);
}

void PaintHeaderBanner(HDC hdc, const RECT& clientRect, const UiTheme& theme,
                       COLORREF accentColor, VectorIconKind iconKind,
                       const std::wstring& title, const std::wstring& subtitle) {
    int bannerH = theme.S(74);
    int stripeH = theme.S(4);

    RECT bgRc = {0, 0, clientRect.right, bannerH};
    HBRUSH hHeaderBr = CreateSolidBrush(theme.colHeaderBg);
    FillRect(hdc, &bgRc, hHeaderBr);
    DeleteObject(hHeaderBr);

    RECT stripeRc = {0, bannerH, clientRect.right, bannerH + stripeH};
    HBRUSH hAccentBr = CreateSolidBrush(accentColor);
    FillRect(hdc, &stripeRc, hAccentBr);

    SetBkMode(hdc, TRANSPARENT);

    // Badge pill on left
    int badgeX = theme.S(18);
    int badgeY = theme.S(16);
    int badgeSize = theme.S(42);
    HPEN hNullPen = CreatePen(PS_NULL, 0, 0);
    HGDIOBJ oldPen = SelectObject(hdc, hNullPen);
    HGDIOBJ oldBr  = SelectObject(hdc, hAccentBr);
    RoundRect(hdc, badgeX, badgeY, badgeX + badgeSize, badgeY + badgeSize, theme.S(10), theme.S(10));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hNullPen);
    DeleteObject(hAccentBr);

    RECT badgeRc = {badgeX, badgeY, badgeX + badgeSize, badgeY + badgeSize};
    DrawVectorIcon(hdc, badgeRc, iconKind, theme.dpi);

    HGDIOBJ oldFont = SelectObject(hdc, theme.fontTitle);
    SetTextColor(hdc, RGB(255, 255, 255));
    int textX = badgeX + badgeSize + theme.S(14);
    RECT titleRc = {textX, theme.S(12), clientRect.right - theme.S(16), theme.S(42)};
    DrawTextW(hdc, title.c_str(), -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    SelectObject(hdc, theme.fontSubtitle);
    SetTextColor(hdc, RGB(191, 219, 254));
    RECT subRc = {textX, theme.S(42), clientRect.right - theme.S(16), theme.S(64)};
    DrawTextW(hdc, subtitle.c_str(), -1, &subRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    SelectObject(hdc, oldFont);
}

void DrawAccentButton(const DRAWITEMSTRUCT* dis, const UiTheme& theme,
                      COLORREF baseColor, COLORREF pressedColor) {
    if (!dis) return;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;

    // Fill outer background first so rounded corners stay crisp
    FillRect(hdc, &rc, theme.brBg);

    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    bool selected = (dis->itemState & ODS_SELECTED) != 0;
    bool focused  = (dis->itemState & ODS_FOCUS) != 0;

    COLORREF fillCol = disabled ? RGB(203, 213, 225) : (selected ? pressedColor : baseColor);
    COLORREF textCol = disabled ? RGB(100, 116, 139) : RGB(255, 255, 255);

    HBRUSH hBr = CreateSolidBrush(fillCol);
    HPEN hPen  = CreatePen(PS_SOLID, 1, focused ? RGB(15, 23, 42) : fillCol);
    HGDIOBJ oldBr  = SelectObject(hdc, hBr);
    HGDIOBJ oldPen = SelectObject(hdc, hPen);

    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, theme.S(8), theme.S(8));

    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hBr);
    DeleteObject(hPen);

    std::wstring text = GetControlText(dis->hwndItem);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, textCol);
    HGDIOBJ oldFont = SelectObject(hdc, theme.fontBold);
    RECT textRc = rc;
    if (selected) OffsetRect(&textRc, 0, 1);
    DrawTextW(hdc, text.c_str(), -1, &textRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(hdc, oldFont);
}

void DrawModuleCardButton(const DRAWITEMSTRUCT* dis, const UiTheme& theme,
                          COLORREF accentColor, VectorIconKind iconKind,
                          const std::wstring& title, const std::wstring& desc,
                          bool isOpen) {
    if (!dis) return;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;

    FillRect(hdc, &rc, theme.brBg);

    bool selected = (dis->itemState & ODS_SELECTED) != 0;
    bool focused  = (dis->itemState & ODS_FOCUS) != 0;

    COLORREF bgCol     = selected ? RGB(241, 245, 249) : RGB(255, 255, 255);
    COLORREF borderCol = focused ? accentColor : (isOpen ? accentColor : RGB(203, 213, 225));

    HBRUSH hCardBr = CreateSolidBrush(bgCol);
    HPEN hBorderPen = CreatePen(PS_SOLID, (focused || isOpen) ? 2 : 1, borderCol);
    HGDIOBJ oldBr  = SelectObject(hdc, hCardBr);
    HGDIOBJ oldPen = SelectObject(hdc, hBorderPen);
    RoundRect(hdc, rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1, theme.S(12), theme.S(12));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hCardBr);
    DeleteObject(hBorderPen);

    // Left colored accent pill
    int pad = theme.S(14);
    int iconSz = theme.S(52);
    int iconY = rc.top + ((rc.bottom - rc.top) - iconSz) / 2;
    HBRUSH hAccBr = CreateSolidBrush(accentColor);
    HPEN hNullPen = CreatePen(PS_NULL, 0, 0);
    oldBr  = SelectObject(hdc, hAccBr);
    oldPen = SelectObject(hdc, hNullPen);
    RoundRect(hdc, rc.left + pad, iconY, rc.left + pad + iconSz, iconY + iconSz, theme.S(12), theme.S(12));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hAccBr);
    DeleteObject(hNullPen);

    SetBkMode(hdc, TRANSPARENT);
    RECT iconRc = {rc.left + pad, iconY, rc.left + pad + iconSz, iconY + iconSz};
    DrawVectorIcon(hdc, iconRc, iconKind, theme.dpi);

    int textX = rc.left + pad + iconSz + theme.S(16);
    int rightMargin = rc.right - theme.S(105);

    HGDIOBJ oldFont = SelectObject(hdc, theme.fontCardTitle);
    SetTextColor(hdc, theme.colText);
    RECT titleRc = {textX, rc.top + theme.S(14), rightMargin, rc.top + theme.S(38)};
    DrawTextW(hdc, title.c_str(), -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    SelectObject(hdc, theme.fontNormal);
    SetTextColor(hdc, theme.colMuted);
    RECT descRc = {textX, rc.top + theme.S(40), rightMargin, rc.bottom - theme.S(10)};
    DrawTextW(hdc, desc.c_str(), -1, &descRc, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

    // Right status pill ("Pencereyi Aç →" or "Açık ●")
    int pillW = theme.S(86);
    int pillH = theme.S(28);
    int pillX = rc.right - pillW - theme.S(14);
    int pillY = rc.top + ((rc.bottom - rc.top) - pillH) / 2;

    HBRUSH hPillBr = CreateSolidBrush(isOpen ? RGB(220, 252, 231) : RGB(241, 245, 249));
    HPEN hPillPen  = CreatePen(PS_SOLID, 1, isOpen ? RGB(22, 163, 74) : RGB(203, 213, 225));
    oldBr  = SelectObject(hdc, hPillBr);
    oldPen = SelectObject(hdc, hPillPen);
    RoundRect(hdc, pillX, pillY, pillX + pillW, pillY + pillH, theme.S(14), theme.S(14));
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(hPillBr);
    DeleteObject(hPillPen);

    SelectObject(hdc, theme.fontBold);
    SetTextColor(hdc, isOpen ? RGB(21, 128, 61) : accentColor);
    RECT pillRc = {pillX, pillY, pillX + pillW, pillY + pillH};
    std::wstring pillText = isOpen ? L"Açık ●" : L"Aç  →";
    DrawTextW(hdc, pillText.c_str(), -1, &pillRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(hdc, oldFont);
}

std::wstring GetControlText(HWND hwnd) {
    if (!hwnd) return {};
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    int copied = GetWindowTextW(hwnd, buf.data(), len + 1);
    buf.resize(static_cast<size_t>(std::max(0, copied)));
    return buf;
}

void SetControlText(HWND hwnd, const std::wstring& text) {
    if (hwnd) SetWindowTextW(hwnd, text.c_str());
}

void AppendLogLine(HWND hEdit, const std::wstring& line) {
    if (!hEdit) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t ts[32];
    std::swprintf(ts, 32, L"[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);
    std::wstring full = std::wstring(ts) + line + L"\r\n";

    int curLen = GetWindowTextLengthW(hEdit);
    if (curLen > 24000) {
        // Trim oldest portion to keep edit control snappy
        SendMessageW(hEdit, EM_SETSEL, 0, 8000);
        SendMessageW(hEdit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
        curLen = GetWindowTextLengthW(hEdit);
    }
    SendMessageW(hEdit, EM_SETSEL, curLen, curLen);
    SendMessageW(hEdit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(full.c_str()));
    SendMessageW(hEdit, EM_SCROLLCARET, 0, 0);
}

void ClearLog(HWND hEdit) {
    if (hEdit) SetWindowTextW(hEdit, L"");
}

void SetCueBanner(HWND hEdit, const std::wstring& placeholder) {
    if (hEdit) {
        SendMessageW(hEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(placeholder.c_str()));
    }
}

HWND CreateLabel(HWND parent, const UiTheme& t, const std::wstring& text,
                 int x, int y, int w, int h, int id, bool bold, DWORD extraStyle) {
    HWND hw = CreateWindowExW(
        0, L"STATIC", text.c_str(),
        WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extraStyle,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? t.fontBold : t.fontNormal), TRUE);
    return hw;
}

HWND CreateEdit(HWND parent, const UiTheme& t, const std::wstring& text,
                int x, int y, int w, int h, int id, DWORD extraStyle) {
    HWND hw = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extraStyle,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontNormal), TRUE);
    return hw;
}

HWND CreateButton(HWND parent, const UiTheme& t, const std::wstring& text,
                  int x, int y, int w, int h, int id, DWORD extraStyle) {
    HWND hw = CreateWindowExW(
        0, L"BUTTON", text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | extraStyle,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontNormal), TRUE);
    return hw;
}

HWND CreateAccentButton(HWND parent, const UiTheme& t, const std::wstring& text,
                        int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(
        0, L"BUTTON", text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontBold), TRUE);
    return hw;
}

HWND CreateGroupBox(HWND parent, const UiTheme& t, const std::wstring& text,
                    int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(
        0, L"BUTTON", text.c_str(),
        WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontBold), TRUE);
    return hw;
}

HWND CreateCombo(HWND parent, const UiTheme& t, int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(
        0, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontNormal), TRUE);
    return hw;
}

HWND CreateRadio(HWND parent, const UiTheme& t, const std::wstring& text,
                 int x, int y, int w, int h, int id, bool groupStart) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON;
    if (groupStart) style |= WS_GROUP;
    HWND hw = CreateWindowExW(
        0, L"BUTTON", text.c_str(), style,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontNormal), TRUE);
    return hw;
}

HWND CreateCheckbox(HWND parent, const UiTheme& t, const std::wstring& text,
                    int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(
        0, L"BUTTON", text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontNormal), TRUE);
    return hw;
}

HWND CreateProgress(HWND parent, const UiTheme& t, int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(
        0, PROGRESS_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, PBM_SETRANGE32, 0, 1000);
    return hw;
}

HWND CreateLogBox(HWND parent, const UiTheme& t, int x, int y, int w, int h, int id) {
    HWND hw = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
        t.S(x), t.S(y), t.S(w), t.S(h),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontMono), TRUE);
    return hw;
}

static const wchar_t kMediaOpenFilter[] =
    L"Video / Medya Dosyaları (*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.flv;*.m4v;*.ts;*.mpg;*.mpeg;*.mp3;*.wav;*.m4a)\0"
    L"*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.flv;*.m4v;*.ts;*.mts;*.m2ts;*.mpg;*.mpeg;*.3gp;*.mp3;*.wav;*.m4a;*.flac\0"
    L"Tüm Dosyalar (*.*)\0*.*\0\0";

std::wstring OpenSingleMediaDialog(HWND owner, const std::wstring& title) {
    std::vector<wchar_t> fileBuf(4096, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = kMediaOpenFilter;
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (GetOpenFileNameW(&ofn)) {
        return std::wstring(fileBuf.data());
    }
    return {};
}

std::vector<std::wstring> OpenMultipleMediaDialog(HWND owner, const std::wstring& title) {
    std::vector<wchar_t> fileBuf(65536, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = kMediaOpenFilter;
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;

    std::vector<std::wstring> result;
    if (!GetOpenFileNameW(&ofn)) return result;

    const wchar_t* p = fileBuf.data();
    std::wstring first(p);
    p += first.size() + 1;

    if (*p == L'\0') {
        // Single file selected
        result.push_back(first);
    } else {
        // Multi-select: first is directory, subsequent null-terminated entries are filenames
        std::filesystem::path dir(first);
        while (*p != L'\0') {
            std::wstring name(p);
            result.push_back((dir / name).wstring());
            p += name.size() + 1;
        }
    }
    return result;
}

std::wstring SaveMediaDialog(HWND owner, const std::wstring& title,
                             const std::wstring& suggestedPath,
                             const wchar_t* filter,
                             const std::wstring& defaultExt) {
    std::vector<wchar_t> fileBuf(4096, L'\0');
    std::wstring initDir;
    if (!suggestedPath.empty()) {
        std::filesystem::path sp(suggestedPath);
        std::wstring fname = sp.filename().wstring();
        if (fname.size() < fileBuf.size() - 1) {
            std::copy(fname.begin(), fname.end(), fileBuf.begin());
        }
        initDir = sp.parent_path().wstring();
    }

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
    ofn.lpstrInitialDir = initDir.empty() ? nullptr : initDir.c_str();
    ofn.lpstrTitle = title.c_str();
    ofn.lpstrDefExt = defaultExt.empty() ? nullptr : defaultExt.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;

    if (GetSaveFileNameW(&ofn)) {
        return std::wstring(fileBuf.data());
    }
    return {};
}

std::wstring OpenExecutableDialog(HWND owner, const std::wstring& title, const std::wstring& initialPath) {
    std::vector<wchar_t> fileBuf(4096, L'\0');
    std::wstring initDir;
    if (!initialPath.empty()) {
        initDir = std::filesystem::path(initialPath).parent_path().wstring();
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"FFmpeg (ffmpeg.exe)\0ffmpeg.exe\0Uygulamalar (*.exe)\0*.exe\0Tüm Dosyalar (*.*)\0*.*\0\0";
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
    ofn.lpstrInitialDir = initDir.empty() ? nullptr : initDir.c_str();
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (GetOpenFileNameW(&ofn)) {
        return std::wstring(fileBuf.data());
    }
    return {};
}

std::wstring BrowseFolderDialog(HWND owner, const std::wstring& title, const std::wstring& initialDir) {
    std::wstring result;
    IFileDialog* pfd = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd));
    if (SUCCEEDED(hr) && pfd) {
        DWORD opts = 0;
        if (SUCCEEDED(pfd->GetOptions(&opts))) {
            pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        if (!title.empty()) {
            pfd->SetTitle(title.c_str());
        }
        if (!initialDir.empty()) {
            IShellItem* psiInit = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(initialDir.c_str(), nullptr, IID_PPV_ARGS(&psiInit)))) {
                pfd->SetFolder(psiInit);
                psiInit->Release();
            }
        }
        if (SUCCEEDED(pfd->Show(owner))) {
            IShellItem* psi = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
                PWSTR path = nullptr;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    result = path;
                    CoTaskMemFree(path);
                }
                psi->Release();
            }
        }
        pfd->Release();
    }
    return result;
}

void OpenPathInExplorer(const std::wstring& path) {
    if (path.empty()) return;
    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return;

    if ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        std::wstring param = L"/select,\"" + path + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

std::vector<std::wstring> ExtractDroppedFiles(HDROP hDrop) {
    std::vector<std::wstring> files;
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        if (len > 0) {
            std::wstring path(len + 1, L'\0');
            DragQueryFileW(hDrop, i, path.data(), len + 1);
            path.resize(len);
            files.push_back(std::move(path));
        }
    }
    DragFinish(hDrop);
    return files;
}

} // namespace videox
