#include "enhance_window.h"

namespace videox {

namespace {

constexpr wchar_t kEnhanceClassName[]  = L"VideoX_EnhanceWindow_Class";
constexpr COLORREF kEnhanceAccent      = RGB(217, 119, 6);
constexpr COLORREF kEnhanceAccentPress = RGB(180, 83, 9);

enum EnhanceCtrlId {
    IDC_EDIT_INPUT = 5001,
    IDC_BTN_BROWSE_IN,
    IDC_LBL_INFO,
    IDC_CMB_PRESET,
    IDC_CMB_UPSCALE,
    IDC_CMB_SHARPEN,
    IDC_CMB_DENOISE,
    IDC_CMB_COLOR,
    IDC_CMB_AUDIO,
    IDC_CMB_QUALITY,
    IDC_CHK_DEBAND,
    IDC_CHK_DESHAKE,
    IDC_CHK_DEINTERLACE,
    IDC_CHK_GPU,
    IDC_CHK_HEVC,
    IDC_EDIT_OUTPUT,
    IDC_BTN_BROWSE_OUT,
    IDC_BTN_START,
    IDC_BTN_PREVIEW,
    IDC_BTN_CANCEL,
    IDC_BTN_OPEN_OUT,
    IDC_LBL_STATUS,
    IDC_PROGRESS,
    IDC_EDIT_LOG
};

struct EnhanceProbeResult {
    uint64_t seq = 0;
    MediaInfo info;
};

} // namespace

EnhanceWindow::EnhanceWindow(HWND mainOwner) : mainOwner_(mainOwner) {}

EnhanceWindow::~EnhanceWindow() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    theme_.Destroy();
}

bool EnhanceWindow::Show() {
    if (IsOpen()) {
        Focus();
        return true;
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &EnhanceWindow::StaticWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kEnhanceClassName;
    RegisterClassExW(&wc);

    int dpi = GetWindowDpiSafe(mainOwner_);
    theme_.Init(dpi);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = {0, 0, theme_.S(760), theme_.S(700)};
    AdjustWindowRectEx(&rc, style, FALSE, WS_EX_ACCEPTFILES);

    hwnd_ = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        kEnhanceClassName,
        L"VideoX Studio — Video Kalite İyileştirme Modülü",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return false;

    CenterWindowOnWorkArea(hwnd_, 50, -10);
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    return true;
}

void EnhanceWindow::Focus() {
    if (!IsOpen()) return;
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void EnhanceWindow::ForceCancelAndClose() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    if (IsOpen()) DestroyWindow(hwnd_);
}

LRESULT CALLBACK EnhanceWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    EnhanceWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<EnhanceWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<EnhanceWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void EnhanceWindow::CreateControls() {
    const auto& t = theme_;
    auto env = GetCurrentFFmpegEnv();

    // 1. Source Video
    CreateGroupBox(hwnd_, t, L" 1. Kaynak Video (Dosyayı bu pencereye sürükleyip bırakabilirsiniz) ", 16, 90, 728, 98);
    edInput_ = CreateEdit(hwnd_, t, L"", 28, 114, 606, 25, IDC_EDIT_INPUT, ES_READONLY);
    SetCueBanner(edInput_, L"Kalitesini iyileştirmek istediğiniz video dosyasını seçin veya sürükleyin...");
    btnBrowseIn_ = CreateButton(hwnd_, t, L"Gözat...", 642, 113, 90, 27, IDC_BTN_BROWSE_IN);
    lblInfo_ = CreateLabel(hwnd_, t, L"Video bilgisi: Henüz dosya seçilmedi.", 28, 148, 704, 28, IDC_LBL_INFO, false);

    // 2. Enhancement Profile & Controls
    CreateGroupBox(hwnd_, t, L" 2. Kalite İyileştirme Profili ve Filtre Ayarları ", 16, 198, 728, 246);

    CreateLabel(hwnd_, t, L"Hazır Profil:", 28, 225, 112, 20, 0, true);
    cmbPreset_ = CreateCombo(hwnd_, t, 144, 221, 588, 220, IDC_CMB_PRESET);
    const wchar_t* presets[] = {
        L"Genel Kalite Artırma (Önerilen — Hızlı ve Dengeli)",
        L"Bulanık / Düşük Çözünürlük Netleştirme (1080p Upscale)",
        L"Gece / Karanlık ve Kumlu Video Kurtarma",
        L"Eski Kamera / VHS Restorasyonu (Deinterlace + Temizleme)",
        L"Canlı Sinematik Görünüm (Sosyal Medya)",
        L"Özel Ayarlar (Manuel)"
    };
    for (auto* p : presets) SendMessageW(cmbPreset_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p));

    // Row 2: Upscale & Sharpen
    CreateLabel(hwnd_, t, L"Çözünürlük Yükselt:", 28, 261, 122, 20, 0, true);
    cmbUpscale_ = CreateCombo(hwnd_, t, 154, 257, 206, 180, IDC_CMB_UPSCALE);
    const wchar_t* upscales[] = {
        L"Orijinali Koru",
        L"1080p Full HD (Lanczos)",
        L"1440p 2K QHD (Lanczos)",
        L"4K UHD (Lanczos)",
        L"2x Büyüt (Lanczos)"
    };
    for (auto* u : upscales) SendMessageW(cmbUpscale_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(u));

    CreateLabel(hwnd_, t, L"Netleştirme (CAS):", 380, 261, 116, 20, 0, true);
    cmbSharpen_ = CreateCombo(hwnd_, t, 500, 257, 232, 160, IDC_CMB_SHARPEN);
    const wchar_t* sharpens[] = {
        L"Kapalı",
        L"Hafif (Doğal Detay)",
        L"Orta (Önerilen - CAS)",
        L"Güçlü (Maksimum Keskinlik)"
    };
    for (auto* s : sharpens) SendMessageW(cmbSharpen_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

    // Row 3: Denoise & Color
    CreateLabel(hwnd_, t, L"Gürültü Giderme:", 28, 299, 122, 20, 0, true);
    cmbDenoise_ = CreateCombo(hwnd_, t, 154, 295, 206, 180, IDC_CMB_DENOISE);
    const wchar_t* denoises[] = {
        L"Kapalı",
        L"Hafif 3D (Çok Hızlı)",
        L"Orta 3D (Dengeli)",
        L"Güçlü Gece / Kumlanma (ATA)",
        L"Derin Temizleme (NLMeans - Yavaş)"
    };
    for (auto* d : denoises) SendMessageW(cmbDenoise_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d));

    CreateLabel(hwnd_, t, L"Renk ve Kontrast:", 380, 299, 116, 20, 0, true);
    cmbColor_ = CreateCombo(hwnd_, t, 500, 295, 232, 180, IDC_CMB_COLOR);
    const wchar_t* colors[] = {
        L"Orijinal Renkler",
        L"Doğal Canlılık (Önerilen)",
        L"Canlı / Parlak Renkler",
        L"Karanlık Video Aydınlatma",
        L"Sinematik Kontrast ve Ton"
    };
    for (auto* c : colors) SendMessageW(cmbColor_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c));

    // Row 4: Audio & Output Quality
    CreateLabel(hwnd_, t, L"Ses İyileştirme:", 28, 337, 122, 20, 0, true);
    cmbAudio_ = CreateCombo(hwnd_, t, 154, 333, 206, 160, IDC_CMB_AUDIO);
    const wchar_t* audios[] = {
        L"Orijinal Sesi Koru (-c:a copy)",
        L"Ses Düzeyini Dengele (EBU R128)",
        L"Gürültü Temizle + Dengele"
    };
    for (auto* a : audios) SendMessageW(cmbAudio_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(a));

    CreateLabel(hwnd_, t, L"Çıkış Kalitesi:", 380, 337, 116, 20, 0, true);
    cmbQuality_ = CreateCombo(hwnd_, t, 500, 333, 232, 160, IDC_CMB_QUALITY);
    const wchar_t* qualities[] = {
        L"Çok Yüksek Kalite (CRF 18 - Önerilen)",
        L"Yüksek / Dengeli (CRF 21)",
        L"Orta / Küçük Boyut (CRF 25)"
    };
    for (auto* q : qualities) SendMessageW(cmbQuality_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(q));

    // Row 5: Restoration toggles
    chkDeband_      = CreateCheckbox(hwnd_, t, L"Bantlanma Giderme (Deband)", 28, 374, 212, 22, IDC_CHK_DEBAND);
    chkDeshake_     = CreateCheckbox(hwnd_, t, L"Sarsıntı Azaltma (Deshake)", 250, 374, 210, 22, IDC_CHK_DESHAKE);
    chkDeinterlace_ = CreateCheckbox(hwnd_, t, L"Tarama Çizgisi Gider (Deinterlace)", 472, 374, 258, 22, IDC_CHK_DEINTERLACE);

    // Row 6: GPU & Codec
    chkGpu_  = CreateCheckbox(hwnd_, t, L"NVIDIA GPU Hızlandırma (NVENC — Çok Hızlı)", 28, 406, 326, 22, IDC_CHK_GPU);
    chkHevc_ = CreateCheckbox(hwnd_, t, L"H.265 / HEVC Codec (Daha Küçük Dosya Boyutu)", 370, 406, 355, 22, IDC_CHK_HEVC);

    SendMessageW(chkGpu_, BM_SETCHECK, env.hasNvencH264 ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(chkGpu_, env.hasNvencH264 ? TRUE : FALSE);

    // 3. Output File
    CreateGroupBox(hwnd_, t, L" 3. Çıkış Dosyası ", 16, 454, 728, 64);
    edOutput_ = CreateEdit(hwnd_, t, L"", 28, 478, 606, 25, IDC_EDIT_OUTPUT);
    SetCueBanner(edOutput_, L"İyileştirilmiş video çıkış yolu otomatik önerilir...");
    btnBrowseOut_ = CreateButton(hwnd_, t, L"Seç...", 642, 477, 90, 27, IDC_BTN_BROWSE_OUT);

    // 4. Action Buttons & Progress
    btnStart_   = CreateAccentButton(hwnd_, t, L"Videoyu İyileştir", 16, 530, 195, 38, IDC_BTN_START);
    btnPreview_ = CreateButton(hwnd_, t, L"5 sn Önizleme", 221, 530, 125, 38, IDC_BTN_PREVIEW);
    btnCancel_  = CreateButton(hwnd_, t, L"İptal Et", 356, 530, 95, 38, IDC_BTN_CANCEL);
    btnOpenOut_ = CreateButton(hwnd_, t, L"Çıkışı Aç", 461, 530, 105, 38, IDC_BTN_OPEN_OUT);
    lblStatus_  = CreateLabel(hwnd_, t, L"Hazır", 576, 540, 168, 22, IDC_LBL_STATUS, true);

    EnableWindow(btnCancel_, FALSE);
    EnableWindow(btnOpenOut_, FALSE);

    progress_ = CreateProgress(hwnd_, t, 16, 578, 728, 20, IDC_PROGRESS);
    edLog_    = CreateLogBox(hwnd_, t, 16, 606, 728, 82, IDC_EDIT_LOG);

    // Apply default recommended preset
    SendMessageW(cmbPreset_, CB_SETCURSEL, 0, 0);
    ApplyPreset(0);

    AppendLogLine(edLog_, L"Video Kalite İyileştirme Modülü hazır. Bir video seçin veya sürükleyip bırakın.");
    AppendLogLine(edLog_, L"İpucu: Uzun videolarda tümünü işlemeden önce '5 sn Önizleme' ile sonucu hızla görebilirsiniz.");
}

void EnhanceWindow::ApplyPreset(int presetIndex) {
    if (presetIndex == 5) return; // Custom/Manual
    applyingPreset_ = true;

    auto setCmb = [](HWND h, int idx) { SendMessageW(h, CB_SETCURSEL, static_cast<WPARAM>(idx), 0); };
    auto setChk = [](HWND h, bool v) { SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0); };

    switch (presetIndex) {
        case 0: // Genel Kalite Artırma (Önerilen)
            setCmb(cmbUpscale_, 0); // KeepOriginal
            setCmb(cmbSharpen_, 2); // Medium CAS
            setCmb(cmbDenoise_, 1); // Light 3D
            setCmb(cmbColor_,   1); // NaturalBoost
            setCmb(cmbAudio_,   1); // Loudnorm
            setCmb(cmbQuality_, 0); // CRF 18
            setChk(chkDeband_, true);
            setChk(chkDeshake_, false);
            setChk(chkDeinterlace_, false);
            break;
        case 1: // Bulanık / Düşük Çözünürlük Netleştirme (1080p Upscale)
            setCmb(cmbUpscale_, 1); // 1080p Lanczos
            setCmb(cmbSharpen_, 3); // Strong CAS
            setCmb(cmbDenoise_, 2); // Medium 3D
            setCmb(cmbColor_,   1); // NaturalBoost
            setCmb(cmbAudio_,   1); // Loudnorm
            setCmb(cmbQuality_, 0); // CRF 18
            setChk(chkDeband_, true);
            setChk(chkDeshake_, false);
            setChk(chkDeinterlace_, false);
            break;
        case 2: // Gece / Karanlık ve Kumlu Video Kurtarma
            setCmb(cmbUpscale_, 0); // KeepOriginal
            setCmb(cmbSharpen_, 1); // Light CAS
            setCmb(cmbDenoise_, 3); // Strong Temporal (ATA)
            setCmb(cmbColor_,   3); // BrightenDark
            setCmb(cmbAudio_,   2); // Denoise + Loudnorm
            setCmb(cmbQuality_, 0); // CRF 18
            setChk(chkDeband_, true);
            setChk(chkDeshake_, false);
            setChk(chkDeinterlace_, false);
            break;
        case 3: // Eski Kamera / VHS Restorasyonu
            setCmb(cmbUpscale_, 1); // 1080p Lanczos
            setCmb(cmbSharpen_, 2); // Medium CAS
            setCmb(cmbDenoise_, 2); // Medium 3D
            setCmb(cmbColor_,   2); // Vivid
            setCmb(cmbAudio_,   2); // Denoise + Loudnorm
            setCmb(cmbQuality_, 0); // CRF 18
            setChk(chkDeband_, true);
            setChk(chkDeshake_, false);
            setChk(chkDeinterlace_, true);
            break;
        case 4: // Canlı Sinematik Görünüm
            setCmb(cmbUpscale_, 0); // KeepOriginal
            setCmb(cmbSharpen_, 2); // Medium CAS
            setCmb(cmbDenoise_, 1); // Light 3D
            setCmb(cmbColor_,   4); // Cinematic
            setCmb(cmbAudio_,   1); // Loudnorm
            setCmb(cmbQuality_, 0); // CRF 18
            setChk(chkDeband_, true);
            setChk(chkDeshake_, false);
            setChk(chkDeinterlace_, false);
            break;
    }
    applyingPreset_ = false;
}

void EnhanceWindow::MarkCustomPreset() {
    if (!applyingPreset_) {
        SendMessageW(cmbPreset_, CB_SETCURSEL, 5, 0);
    }
}

void EnhanceWindow::UpdateSuggestedOutput() {
    std::wstring inStr = TrimWide(GetControlText(edInput_));
    if (inStr.empty()) return;
    std::filesystem::path inPath(inStr);
    auto out = inPath.parent_path() / (inPath.stem().wstring() + L"_iyilestirilmis.mp4");
    SetControlText(edOutput_, out.wstring());
}

void EnhanceWindow::SetRunningState(bool running) {
    BOOL en = running ? FALSE : TRUE;
    auto env = GetCurrentFFmpegEnv();

    EnableWindow(btnBrowseIn_, en);
    EnableWindow(cmbPreset_, en);
    EnableWindow(cmbUpscale_, en);
    EnableWindow(cmbSharpen_, en);
    EnableWindow(cmbDenoise_, en);
    EnableWindow(cmbColor_, en);
    EnableWindow(cmbAudio_, en);
    EnableWindow(cmbQuality_, en);
    EnableWindow(chkDeband_, en);
    EnableWindow(chkDeshake_, en);
    EnableWindow(chkDeinterlace_, en);
    EnableWindow(chkGpu_, (!running && env.hasNvencH264) ? TRUE : FALSE);
    EnableWindow(chkHevc_, en);
    EnableWindow(edOutput_, en);
    EnableWindow(btnBrowseOut_, en);
    EnableWindow(btnStart_, en);
    EnableWindow(btnPreview_, en);
    EnableWindow(btnCancel_, running ? TRUE : FALSE);
    if (running) EnableWindow(btnOpenOut_, FALSE);
}

void EnhanceWindow::StartProbe(const std::wstring& path) {
    SetControlText(edInput_, path);
    SetControlText(lblInfo_, L"Video analiz ediliyor (FFprobe)...");
    currentMedia_ = MediaInfo{};
    UpdateSuggestedOutput();

    if (probeThread_.joinable()) probeThread_.join();

    uint64_t seq = ++probeSeq_;
    probing_.store(true);
    auto env = GetCurrentFFmpegEnv();
    HWND targetHwnd = hwnd_;

    probeThread_ = std::thread([this, targetHwnd, path, env, seq]() {
        auto* payload = new EnhanceProbeResult();
        payload->seq = seq;
        payload->info = ProbeMedia(path, env);
        probing_.store(false);
        if (IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_VX_PROBE_DONE, 0, reinterpret_cast<LPARAM>(payload));
        } else {
            delete payload;
        }
    });
}

void EnhanceWindow::OnStartEnhance(bool previewMode) {
    auto env = GetCurrentFFmpegEnv();
    if (!env.ffmpegFound) {
        MessageBoxW(hwnd_, L"FFmpeg bulunamadı! Lütfen ana pencereden ffmpeg.exe yolunu seçin.",
                    L"FFmpeg Bulunamadı", MB_OK | MB_ICONERROR);
        return;
    }

    EnhanceOptions opts;
    opts.inputPath = TrimWide(GetControlText(edInput_));
    std::wstring baseOut = TrimWide(GetControlText(edOutput_));
    if (previewMode && !baseOut.empty()) {
        std::filesystem::path p(baseOut);
        opts.outputPath = (p.parent_path() / (p.stem().wstring() + L"_onizleme5sn" + p.extension().wstring())).wstring();
    } else {
        opts.outputPath = baseOut;
    }

    auto getSel = [](HWND h) { return std::max(0, static_cast<int>(SendMessageW(h, CB_GETCURSEL, 0, 0))); };
    auto getChk = [](HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; };

    opts.upscale     = static_cast<EnhanceUpscale>(getSel(cmbUpscale_));
    opts.sharpen     = static_cast<EnhanceSharpen>(getSel(cmbSharpen_));
    opts.denoise     = static_cast<EnhanceDenoise>(getSel(cmbDenoise_));
    opts.color       = static_cast<EnhanceColor>(getSel(cmbColor_));
    opts.audio       = static_cast<EnhanceAudio>(getSel(cmbAudio_));
    opts.quality     = static_cast<QualityPreset>(getSel(cmbQuality_));
    opts.deband      = getChk(chkDeband_);
    opts.deshake     = getChk(chkDeshake_);
    opts.deinterlace = getChk(chkDeinterlace_);
    opts.useGpu      = getChk(chkGpu_);
    opts.useHevc     = getChk(chkHevc_);

    opts.previewMode = previewMode;
    if (previewMode) {
        opts.previewDurationSec = 5.0;
        // Take 5-second preview from ~20% into video (or 0s for short clips)
        if (currentMedia_.valid && currentMedia_.durationSec > 8.0) {
            opts.previewStartSec = std::floor(currentMedia_.durationSec * 0.20);
        } else {
            opts.previewStartSec = 0.0;
        }
    }

    BuiltCommand cmd = BuildEnhanceCommand(opts, currentMedia_, env);
    if (!cmd.ok) {
        MessageBoxW(hwnd_, cmd.error.c_str(), L"Doğrulama Hatası", MB_OK | MB_ICONWARNING);
        return;
    }

    if (workerThread_.joinable()) workerThread_.join();

    SendMessageW(progress_, PBM_SETPOS, 0, 0);
    SetControlText(lblStatus_, previewMode ? L"Önizleme... %0" : L"İyileştiriliyor... %0");
    AppendLogLine(edLog_, L"--- Başlatılıyor: " + cmd.description + L" ---");
    SetRunningState(true);

    HWND targetHwnd = hwnd_;
    workerThread_ = std::thread([this, targetHwnd, env, cmd, previewMode]() {
        RunResult res = runner_.Execute(
            env.ffmpegPath,
            cmd,
            [targetHwnd](const ProgressPayload& p) {
                if (IsWindow(targetHwnd)) {
                    auto* copy = new ProgressPayload(p);
                    PostMessageW(targetHwnd, WM_VX_PROGRESS,
                                 static_cast<WPARAM>(std::clamp(static_cast<int>(p.percent * 10.0), 0, 1000)),
                                 reinterpret_cast<LPARAM>(copy));
                }
            },
            [targetHwnd](const std::wstring& line) {
                if (IsWindow(targetHwnd)) {
                    PostMessageW(targetHwnd, WM_VX_LOG, 0, reinterpret_cast<LPARAM>(new std::wstring(line)));
                }
            });

        auto* fin = new FinishPayload();
        fin->success = res.success;
        fin->cancelled = res.cancelled;
        fin->exitCode = res.exitCode;
        fin->elapsedSec = res.elapsedSec;
        fin->outputPath = cmd.primaryOutputPath;
        fin->errorDetail = res.errorOutput;
        if (res.cancelled) {
            fin->message = L"Kalite iyileştirme işlemi iptal edildi.";
        } else if (res.success) {
            wchar_t buf[160];
            std::swprintf(buf, 160,
                          previewMode ? L"5 saniyelik önizleme hazır! (%.2f sn)" : L"Video kalitesi iyileştirildi! (%.2f sn)",
                          res.elapsedSec);
            fin->message = buf;
        } else {
            fin->message = L"İyileştirme sırasında hata oluştu (Kod: " + std::to_wstring(res.exitCode) + L").";
        }

        if (IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_VX_FINISHED, res.success ? 1 : 0, reinterpret_cast<LPARAM>(fin));
        } else {
            delete fin;
        }
    });
}

void EnhanceWindow::OnCancel() {
    if (runner_.IsRunning()) {
        SetControlText(lblStatus_, L"İptal ediliyor...");
        EnableWindow(btnCancel_, FALSE);
        runner_.Cancel();
    }
}

LRESULT EnhanceWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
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
            PaintHeaderBanner(hdc, rc, theme_, kEnhanceAccent, VectorIconKind::Enhance,
                              L"Video Kalite İyileştirme Modülü",
                              L"Çözünürlük yükseltme (4K/1080p), CAS netleştirme, gürültü giderme, renk ve ses iyileştirme");
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, TRANSPARENT);
            if (ctrl == lblInfo_) {
                SetTextColor(hdc, currentMedia_.valid ? RGB(180, 83, 9) : theme_.colMuted);
            } else if (ctrl == lblStatus_) {
                SetTextColor(hdc, kEnhanceAccent);
            } else {
                SetTextColor(hdc, theme_.colText);
            }
            return reinterpret_cast<LRESULT>(theme_.brBg);
        }

        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (dis && dis->CtlID == IDC_BTN_START) {
                DrawAccentButton(dis, theme_, kEnhanceAccent, kEnhanceAccentPress);
                return TRUE;
            }
            break;
        }

        case WM_DROPFILES: {
            auto files = ExtractDroppedFiles(reinterpret_cast<HDROP>(wParam));
            if (!runner_.IsRunning() && !files.empty()) {
                StartProbe(files[0]);
            }
            return 0;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (code == BN_CLICKED) {
                switch (id) {
                    case IDC_BTN_BROWSE_IN: {
                        auto f = OpenSingleMediaDialog(hwnd_, L"İyileştirilecek Video Dosyasını Seçin");
                        if (!f.empty()) StartProbe(f);
                        return 0;
                    }
                    case IDC_BTN_BROWSE_OUT: {
                        static const wchar_t kSaveFilter[] =
                            L"MP4 Video (*.mp4)\0*.mp4\0MKV Video (*.mkv)\0*.mkv\0MOV Video (*.mov)\0*.mov\0Tüm Dosyalar (*.*)\0*.*\0\0";
                        auto p = SaveMediaDialog(hwnd_, L"İyileştirilen Videoyu Kaydet", GetControlText(edOutput_), kSaveFilter, L"mp4");
                        if (!p.empty()) SetControlText(edOutput_, p);
                        return 0;
                    }
                    case IDC_CHK_DEBAND:
                    case IDC_CHK_DESHAKE:
                    case IDC_CHK_DEINTERLACE:
                        MarkCustomPreset();
                        return 0;
                    case IDC_BTN_START:    OnStartEnhance(false); return 0;
                    case IDC_BTN_PREVIEW:  OnStartEnhance(true); return 0;
                    case IDC_BTN_CANCEL:   OnCancel(); return 0;
                    case IDC_BTN_OPEN_OUT: OpenPathInExplorer(lastOutputPath_); return 0;
                }
            } else if (code == CBN_SELCHANGE) {
                if (id == IDC_CMB_PRESET) {
                    int idx = static_cast<int>(SendMessageW(cmbPreset_, CB_GETCURSEL, 0, 0));
                    ApplyPreset(idx);
                    return 0;
                } else if (id == IDC_CMB_UPSCALE || id == IDC_CMB_SHARPEN ||
                           id == IDC_CMB_DENOISE || id == IDC_CMB_COLOR ||
                           id == IDC_CMB_AUDIO   || id == IDC_CMB_QUALITY) {
                    MarkCustomPreset();
                    return 0;
                }
            }
            break;
        }

        case WM_VX_PROBE_DONE: {
            std::unique_ptr<EnhanceProbeResult> res(reinterpret_cast<EnhanceProbeResult*>(lParam));
            if (res && res->seq == probeSeq_.load()) {
                currentMedia_ = res->info;
                SetControlText(lblInfo_, currentMedia_.SummaryText());
                if (currentMedia_.valid) {
                    AppendLogLine(edLog_, L"Yüklendi: " + std::filesystem::path(currentMedia_.filePath).filename().wstring() +
                                  L" (" + currentMedia_.ResolutionText() + L")");
                } else {
                    AppendLogLine(edLog_, L"Uyarı: " + currentMedia_.error);
                }
                InvalidateRect(lblInfo_, nullptr, TRUE);
            }
            return 0;
        }

        case WM_VX_PROGRESS: {
            std::unique_ptr<ProgressPayload> p(reinterpret_cast<ProgressPayload*>(lParam));
            if (p) {
                SendMessageW(progress_, PBM_SETPOS, static_cast<WPARAM>(wParam), 0);
                wchar_t st[128];
                if (!p->speed.empty()) {
                    std::swprintf(st, 128, L"İşleniyor... %%%.1f (%ls)", p->percent, p->speed.c_str());
                } else {
                    std::swprintf(st, 128, L"İşleniyor... %%%.1f", p->percent);
                }
                SetControlText(lblStatus_, st);
            }
            return 0;
        }

        case WM_VX_LOG: {
            std::unique_ptr<std::wstring> line(reinterpret_cast<std::wstring*>(lParam));
            if (line) AppendLogLine(edLog_, *line);
            return 0;
        }

        case WM_VX_FINISHED: {
            std::unique_ptr<FinishPayload> fin(reinterpret_cast<FinishPayload*>(lParam));
            SetRunningState(false);
            if (fin) {
                if (fin->success) {
                    SendMessageW(progress_, PBM_SETPOS, 1000, 0);
                    lastOutputPath_ = fin->outputPath;
                    EnableWindow(btnOpenOut_, TRUE);
                    SetControlText(lblStatus_, fin->message);
                    AppendLogLine(edLog_, L"✓ " + fin->message + L" -> " + fin->outputPath);
                    MessageBoxW(hwnd_, (fin->message + L"\n\nÇıkış:\n" + fin->outputPath).c_str(),
                                L"İyileştirme Tamamlandı", MB_OK | MB_ICONINFORMATION);
                } else if (fin->cancelled) {
                    SendMessageW(progress_, PBM_SETPOS, 0, 0);
                    SetControlText(lblStatus_, L"İptal edildi");
                    AppendLogLine(edLog_, L"■ " + fin->message);
                } else {
                    SendMessageW(progress_, PBM_SETPOS, 0, 0);
                    SetControlText(lblStatus_, L"Hata oluştu");
                    AppendLogLine(edLog_, L"✖ " + fin->message);
                    std::wstring msgText = fin->message;
                    if (!fin->errorDetail.empty()) {
                        msgText += L"\n\nDetay:\n" + fin->errorDetail.substr(0, 600);
                    }
                    MessageBoxW(hwnd_, msgText.c_str(), L"Hata", MB_OK | MB_ICONERROR);
                }
            }
            return 0;
        }

        case WM_CLOSE: {
            if (runner_.IsRunning()) {
                int ans = MessageBoxW(hwnd_,
                                      L"Video kalite iyileştirme işlemi devam ediyor.\nİptal edip pencereyi kapatmak istiyor musunuz?",
                                      L"İşlem Devam Ediyor", MB_YESNO | MB_ICONWARNING);
                if (ans != IDYES) return 0;
                runner_.Cancel();
            }
            DestroyWindow(hwnd_);
            return 0;
        }

        case WM_DESTROY: {
            runner_.Cancel();
            if (workerThread_.joinable()) workerThread_.join();
            if (probeThread_.joinable()) probeThread_.join();
            hwnd_ = nullptr;
            if (mainOwner_ && IsWindow(mainOwner_)) {
                PostMessageW(mainOwner_, WM_VX_CHILD_CLOSED, static_cast<WPARAM>(ModuleId::Enhance), 0);
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace videox
