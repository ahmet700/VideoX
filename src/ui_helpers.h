#pragma once

#include "common.h"

namespace videox {

struct UiTheme {
    int dpi = 96;

    HFONT fontNormal = nullptr;
    HFONT fontBold = nullptr;
    HFONT fontTitle = nullptr;
    HFONT fontSubtitle = nullptr;
    HFONT fontCardTitle = nullptr;
    HFONT fontSmall = nullptr;
    HFONT fontMono = nullptr;

    COLORREF colBg = RGB(243, 246, 250);
    COLORREF colCard = RGB(255, 255, 255);
    COLORREF colBorder = RGB(212, 221, 232);
    COLORREF colHeaderBg = RGB(15, 23, 42);
    COLORREF colText = RGB(15, 23, 42);
    COLORREF colMuted = RGB(71, 85, 105);
    COLORREF colInfoBg = RGB(239, 246, 255);
    COLORREF colSuccess = RGB(5, 150, 105);
    COLORREF colWarning = RGB(180, 83, 9);
    COLORREF colDanger = RGB(220, 38, 38);

    HBRUSH brBg = nullptr;
    HBRUSH brCard = nullptr;
    HBRUSH brInfoBg = nullptr;

    void Init(int windowDpi);
    void Destroy();

    int S(int px) const { return MulDiv(px, dpi, 96); }
};

int GetWindowDpiSafe(HWND hwnd);
void CenterWindowOnWorkArea(HWND hwnd, int offsetX = 0, int offsetY = 0);

enum class VectorIconKind {
    AppPlay = 0,
    Split = 1,
    Merge = 2,
    Convert = 3,
    Enhance = 4
};

// Draws a crisp white vector icon centered inside rc
void DrawVectorIcon(HDC hdc, const RECT& rc, VectorIconKind kind, int dpi);

// Draws the modern top banner header on a form window
void PaintHeaderBanner(HDC hdc, const RECT& clientRect, const UiTheme& theme,
                       COLORREF accentColor, VectorIconKind iconKind,
                       const std::wstring& title, const std::wstring& subtitle);

// Draws a rounded modern primary/accent button (used in WM_DRAWITEM for BS_OWNERDRAW buttons)
void DrawAccentButton(const DRAWITEMSTRUCT* dis, const UiTheme& theme,
                      COLORREF baseColor, COLORREF hoverOrPressedColor);

// Draws a modern dashboard launcher card button on MainWindow
void DrawModuleCardButton(const DRAWITEMSTRUCT* dis, const UiTheme& theme,
                          COLORREF accentColor, VectorIconKind iconKind,
                          const std::wstring& title, const std::wstring& desc,
                          bool isOpen);

// Control helpers
std::wstring GetControlText(HWND hwnd);
void SetControlText(HWND hwnd, const std::wstring& text);
void AppendLogLine(HWND hEdit, const std::wstring& line);
void ClearLog(HWND hEdit);
void SetCueBanner(HWND hEdit, const std::wstring& placeholder);

// Control creators with automatic DPI scaling & font application
HWND CreateLabel(HWND parent, const UiTheme& t, const std::wstring& text,
                 int x, int y, int w, int h, int id = 0, bool bold = false, DWORD extraStyle = 0);
HWND CreateEdit(HWND parent, const UiTheme& t, const std::wstring& text,
                int x, int y, int w, int h, int id, DWORD extraStyle = 0);
HWND CreateButton(HWND parent, const UiTheme& t, const std::wstring& text,
                  int x, int y, int w, int h, int id, DWORD extraStyle = 0);
HWND CreateAccentButton(HWND parent, const UiTheme& t, const std::wstring& text,
                        int x, int y, int w, int h, int id);
HWND CreateGroupBox(HWND parent, const UiTheme& t, const std::wstring& text,
                    int x, int y, int w, int h, int id = 0);
HWND CreateCombo(HWND parent, const UiTheme& t, int x, int y, int w, int h, int id);
HWND CreateRadio(HWND parent, const UiTheme& t, const std::wstring& text,
                 int x, int y, int w, int h, int id, bool groupStart = false);
HWND CreateCheckbox(HWND parent, const UiTheme& t, const std::wstring& text,
                    int x, int y, int w, int h, int id);
HWND CreateProgress(HWND parent, const UiTheme& t, int x, int y, int w, int h, int id);
HWND CreateLogBox(HWND parent, const UiTheme& t, int x, int y, int w, int h, int id);

// Modern File / Folder dialogs
std::wstring OpenSingleMediaDialog(HWND owner, const std::wstring& title);
std::vector<std::wstring> OpenMultipleMediaDialog(HWND owner, const std::wstring& title);
std::wstring SaveMediaDialog(HWND owner, const std::wstring& title,
                             const std::wstring& suggestedPath,
                             const wchar_t* filter,
                             const std::wstring& defaultExt);
std::wstring OpenExecutableDialog(HWND owner, const std::wstring& title, const std::wstring& initialPath);
std::wstring BrowseFolderDialog(HWND owner, const std::wstring& title, const std::wstring& initialDir = L"");

// Explorer helper
void OpenPathInExplorer(const std::wstring& path);

// Extract dropped file paths from WM_DROPFILES
std::vector<std::wstring> ExtractDroppedFiles(HDROP hDrop);

} // namespace videox
