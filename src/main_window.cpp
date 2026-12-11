#include "main_window.h"

namespace videox {

namespace {

constexpr wchar_t kMainClassName[] = L"VideoX_MainWindow_Class";
constexpr COLORREF kMainAccent     = RGB(37, 99, 235);
constexpr COLORREF kSplitAccent    = RGB(2, 132, 199);
constexpr COLORREF kMergeAccent    = RGB(5, 150, 105);
constexpr COLORREF kConvertAccent  = RGB(124, 58, 237);
constexpr COLORREF kEnhanceAccent  = RGB(217, 119, 6);

enum MainCtrlId {
    IDC_LBL_ENV = 1001,
    IDC_BTN_INCLUDE_DIR,
    IDC_BTN_FFMPEG_PATH,
    IDC_BTN_CARD_SPLIT,
    IDC_BTN_CARD_MERGE,
    IDC_BTN_CARD_CONVERT,
    IDC_BTN_CARD_ENHANCE,
    IDC_LBL_FOOTER
};

} // namespace

MainWindow::~MainWindow() {
    if (envThread_.joinable()) envThread_.join();
    theme_.Destroy();
}

bool MainWindow::CreateAndShow(int nCmdShow) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::StaticWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kMainClassName;
    RegisterClassExW(&wc);

    int dpi = GetWindowDpiSafe(nullptr);
    theme_.Init(dpi);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = {0, 0, theme_.S(640), theme_.S(564)};
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    hwnd_ = CreateWindowExW(
        0,
        kMainClassName,
        L"VideoX Studio — Video Bölme, Birleştirme, Dönüştürme ve Kalite İyileştirme",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return false;

    CenterWindowOnWorkArea(hwnd_);
    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);

    StartEnvProbeAsync();
    return true;
}

LRESULT CALLBACK MainWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void MainWindow::CreateControls() {
    const auto& t = theme_;

    lblEnv_ = CreateLabel(hwnd_, t, L"include\\ klasöründeki FFmpeg DLL dosyaları ve GPU kontrol ediliyor...", 20, 90, 372, 38, IDC_LBL_ENV, true);
    btnIncludeDir_ = CreateButton(hwnd_, t, L"include Klasörü", 400, 94, 108, 30, IDC_BTN_INCLUDE_DIR);
    btnFfmpegPath_ = CreateButton(hwnd_, t, L"FFmpeg Yolu...", 514, 94, 106, 30, IDC_BTN_FFMPEG_PATH);

    btnSplitCard_ = CreateWindowExW(
        0, L"BUTTON", L"Video Bölme",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        t.S(20), t.S(142), t.S(600), t.S(82),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_CARD_SPLIT)),
        GetModuleHandleW(nullptr), nullptr);

    btnMergeCard_ = CreateWindowExW(
        0, L"BUTTON", L"Video Birleştirme",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        t.S(20), t.S(234), t.S(600), t.S(82),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_CARD_MERGE)),
        GetModuleHandleW(nullptr), nullptr);

    btnConvertCard_ = CreateWindowExW(
        0, L"BUTTON", L"Video Dönüştürme",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        t.S(20), t.S(326), t.S(600), t.S(82),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_CARD_CONVERT)),
        GetModuleHandleW(nullptr), nullptr);

    btnEnhanceCard_ = CreateWindowExW(
        0, L"BUTTON", L"Video Kalite İyileştirme",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        t.S(20), t.S(418), t.S(600), t.S(82),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_CARD_ENHANCE)),
        GetModuleHandleW(nullptr), nullptr);

    lblFooter_ = CreateLabel(
        hwnd_, t,
        L"İpucu: Her modül kendi bağımsız penceresinde açılır. Aynı anda birden fazla modülü kullanabilir ve\n"
        L"video dosyalarını doğrudan modül pencerelerine sürükleyip bırakabilirsiniz.",
        20, 512, 600, 40, IDC_LBL_FOOTER, false);

    splitWin_   = std::make_unique<SplitWindow>(hwnd_);
    mergeWin_   = std::make_unique<MergeWindow>(hwnd_);
    convertWin_ = std::make_unique<ConvertWindow>(hwnd_);
    enhanceWin_ = std::make_unique<EnhanceWindow>(hwnd_);
}

void MainWindow::StartEnvProbeAsync(const std::wstring& customFfmpegPath) {
    if (envThread_.joinable()) envThread_.join();
    envReady_ = false;
    SetControlText(lblEnv_, L"FFmpeg ve GPU hızlandırma kontrol ediliyor...");
    HWND target = hwnd_;
    envThread_ = std::thread([target, customFfmpegPath]() {
        FFmpegEnv env = DetectFFmpegEnvironment(customFfmpegPath);
        SetCurrentFFmpegEnv(env);
        if (IsWindow(target)) {
            PostMessageW(target, WM_VX_ENV_READY, 0, 0);
        }
    });
}

void MainWindow::UpdateEnvLabel() {
    auto env = GetCurrentFFmpegEnv();
    envReady_ = true;
    if (!env.ffmpegFound) {
        SetControlText(lblEnv_,
                       L"✖ FFmpeg bulunamadı! FFmpeg DLL dosyalarını include\\ klasörüne ekleyin.");
    } else {
        std::wstring sourceLine;
        if (env.runningFromInclude && env.dllsLoadedFromInclude) {
            sourceLine = L"✓ FFmpeg DLL (include\\): " + std::to_wstring(env.loadedDllCount) +
                         L" DLL yüklendi (avcodec " + env.avcodecVersion + L")";
        } else if (env.runningFromInclude) {
            sourceLine = L"✓ FFmpeg (include\\): Hazır";
        } else {
            sourceLine = L"✓ FFmpeg: " + env.ffmpegPath;
        }
        std::wstring gpuInfo;
        if (env.hasNvencH264 && env.hasNvencHevc) {
            gpuInfo = L"★ GPU Hızlandırma: NVIDIA NVENC (H.264 & HEVC) Hazır";
        } else if (env.hasNvencH264) {
            gpuInfo = L"★ GPU Hızlandırma: NVIDIA NVENC (H.264) Hazır";
        } else {
            gpuInfo = L"● Kodlayıcı: CPU (libx264 / libx265) + Kayıpsız Kopyalama";
        }
        SetControlText(lblEnv_, sourceLine + L"\n" + gpuInfo);
    }
    InvalidateRect(lblEnv_, nullptr, TRUE);
}

void MainWindow::RedrawCards() {
    InvalidateRect(btnSplitCard_, nullptr, FALSE);
    InvalidateRect(btnMergeCard_, nullptr, FALSE);
    InvalidateRect(btnConvertCard_, nullptr, FALSE);
    InvalidateRect(btnEnhanceCard_, nullptr, FALSE);
}

LRESULT MainWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            CreateControls();
            return 0;

        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            FillRect(hdc, &rc, theme_.brBg);
            return 1;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            PaintHeaderBanner(hdc, rc, theme_, kMainAccent, VectorIconKind::AppPlay,
                              L"VideoX Studio",
                              L"C++ & FFmpeg ile Video Bölme, Birleştirme, Dönüştürme ve Kalite İyileştirme");
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, TRANSPARENT);
            if (ctrl == lblEnv_) {
                auto env = GetCurrentFFmpegEnv();
                if (!envReady_) SetTextColor(hdc, theme_.colMuted);
                else SetTextColor(hdc, env.ffmpegFound ? theme_.colSuccess : theme_.colDanger);
            } else if (ctrl == lblFooter_) {
                SetTextColor(hdc, theme_.colMuted);
            } else {
                SetTextColor(hdc, theme_.colText);
            }
            return reinterpret_cast<LRESULT>(theme_.brBg);
        }

        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (!dis) break;
            if (dis->CtlID == IDC_BTN_CARD_SPLIT) {
                DrawModuleCardButton(
                    dis, theme_, kSplitAccent, VectorIconKind::Split,
                    L"Video Bölme (Splitter)",
                    L"Başlangıç–bitiş aralığı kesme, eşit süreli veya eşit sayılı parçalara bölme. Kayıpsız anında (-c copy) veya kare hassas kesim.",
                    splitWin_ && splitWin_->IsOpen());
                return TRUE;
            }
            if (dis->CtlID == IDC_BTN_CARD_MERGE) {
                DrawModuleCardButton(
                    dis, theme_, kMergeAccent, VectorIconKind::Merge,
                    L"Video Birleştirme (Merger)",
                    L"Birden fazla videoyu kayıpsız hızla veya farklı boyut/codec/ses dosyalarını güvenle normalize ederek tek videoda birleştirin.",
                    mergeWin_ && mergeWin_->IsOpen());
                return TRUE;
            }
            if (dis->CtlID == IDC_BTN_CARD_CONVERT) {
                DrawModuleCardButton(
                    dis, theme_, kConvertAccent, VectorIconKind::Convert,
                    L"Video Dönüştürme (Converter)",
                    L"MP4, MKV, MOV, AVI, WEBM, GIF ve MP3/WAV/M4A dönüşümü. Kayıpsız Remux, çözünürlük/FPS ayarı ve NVIDIA GPU hızlandırma.",
                    convertWin_ && convertWin_->IsOpen());
                return TRUE;
            }
            if (dis->CtlID == IDC_BTN_CARD_ENHANCE) {
                DrawModuleCardButton(
                    dis, theme_, kEnhanceAccent, VectorIconKind::Enhance,
                    L"Video Kalite İyileştirme (Enhancer)",
                    L"1080p/2K/4K Lanczos yükseltme, CAS netleştirme, 3D/gece gürültü giderme, renk/kontrast, ses temizleme ve 5 sn hızlı önizleme.",
                    enhanceWin_ && enhanceWin_->IsOpen());
                return TRUE;
            }
            break;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (code == BN_CLICKED) {
                switch (id) {
                    case IDC_BTN_CARD_SPLIT:
                        if (splitWin_) {
                            splitWin_->Show();
                            RedrawCards();
                        }
                        return 0;
                    case IDC_BTN_CARD_MERGE:
                        if (mergeWin_) {
                            mergeWin_->Show();
                            RedrawCards();
                        }
                        return 0;
                    case IDC_BTN_CARD_CONVERT:
                        if (convertWin_) {
                            convertWin_->Show();
                            RedrawCards();
                        }
                        return 0;
                    case IDC_BTN_CARD_ENHANCE:
                        if (enhanceWin_) {
                            enhanceWin_->Show();
                            RedrawCards();
                        }
                        return 0;
                    case IDC_BTN_INCLUDE_DIR: {
                        OpenPathInExplorer(GetIncludeDirectory());
                        return 0;
                    }
                    case IDC_BTN_FFMPEG_PATH: {
                        auto cur = GetCurrentFFmpegEnv().ffmpegPath;
                        auto picked = OpenExecutableDialog(hwnd_, L"ffmpeg.exe Dosyasını Seçin", cur);
                        if (!picked.empty()) {
                            SaveCustomFFmpegPath(picked);
                            StartEnvProbeAsync(picked);
                        }
                        return 0;
                    }
                }
            }
            break;
        }

        case WM_VX_ENV_READY:
            UpdateEnvLabel();
            return 0;

        case WM_VX_CHILD_CLOSED:
            RedrawCards();
            return 0;

        case WM_CLOSE: {
            bool anyBusy = (splitWin_ && splitWin_->IsBusy()) ||
                           (mergeWin_ && mergeWin_->IsBusy()) ||
                           (convertWin_ && convertWin_->IsBusy()) ||
                           (enhanceWin_ && enhanceWin_->IsBusy());
            if (anyBusy) {
                int ans = MessageBoxW(
                    hwnd_,
                    L"Modül pencerelerinden birinde devam eden bir video işlemi var.\n"
                    L"Tüm işlemleri iptal edip uygulamayı kapatmak istiyor musunuz?",
                    L"Aktif İşlem Var",
                    MB_YESNO | MB_ICONWARNING);
                if (ans != IDYES) return 0;
            }
            if (splitWin_)   splitWin_->ForceCancelAndClose();
            if (mergeWin_)   mergeWin_->ForceCancelAndClose();
            if (convertWin_) convertWin_->ForceCancelAndClose();
            if (enhanceWin_) enhanceWin_->ForceCancelAndClose();
            DestroyWindow(hwnd_);
            return 0;
        }

        case WM_DESTROY:
            if (envThread_.joinable()) envThread_.join();
            splitWin_.reset();
            mergeWin_.reset();
            convertWin_.reset();
            enhanceWin_.reset();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace videox
