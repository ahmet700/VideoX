#include "convert_window.h"

namespace videox {

namespace {

constexpr wchar_t kConvertClassName[]  = L"VideoX_ConvertWindow_Class";
constexpr COLORREF kConvertAccent      = RGB(124, 58, 237);
constexpr COLORREF kConvertAccentPress = RGB(109, 40, 217);

enum ConvertCtrlId {
    IDC_EDIT_INPUT = 4001,
    IDC_BTN_BROWSE_IN,
    IDC_LBL_INFO,
    IDC_CMB_FORMAT,
    IDC_CMB_CODEC,
    IDC_CMB_QUALITY,
    IDC_CMB_RES,
    IDC_CMB_FPS,
    IDC_CMB_AUDIO,
    IDC_LBL_HINT,
    IDC_EDIT_OUTPUT,
    IDC_BTN_BROWSE_OUT,
    IDC_BTN_START,
    IDC_BTN_CANCEL,
    IDC_BTN_OPEN_OUT,
    IDC_LBL_STATUS,
    IDC_PROGRESS,
    IDC_EDIT_LOG
};

struct ConvertProbeResult {
    uint64_t seq = 0;
    MediaInfo info;
};

} // namespace

ConvertWindow::ConvertWindow(HWND mainOwner) : mainOwner_(mainOwner) {}

ConvertWindow::~ConvertWindow() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    theme_.Destroy();
}

bool ConvertWindow::Show() {
    if (IsOpen()) {
        Focus();
        return true;
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &ConvertWindow::StaticWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kConvertClassName;
    RegisterClassExW(&wc);

    int dpi = GetWindowDpiSafe(mainOwner_);
    theme_.Init(dpi);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = {0, 0, theme_.S(740), theme_.S(660)};
    AdjustWindowRectEx(&rc, style, FALSE, WS_EX_ACCEPTFILES);

    hwnd_ = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        kConvertClassName,
        L"VideoX Studio — Video Dönüştürme Modülü",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return false;

    CenterWindowOnWorkArea(hwnd_, 30, 30);
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    return true;
}

void ConvertWindow::Focus() {
    if (!IsOpen()) return;
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void ConvertWindow::ForceCancelAndClose() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    if (IsOpen()) DestroyWindow(hwnd_);
}

LRESULT CALLBACK ConvertWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ConvertWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<ConvertWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<ConvertWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ConvertWindow::CreateControls() {
    const auto& t = theme_;

    // 1. Source File
    CreateGroupBox(hwnd_, t, L" 1. Kaynak Video / Medya Dosyası (Sürükleyip bırakabilirsiniz) ", 16, 90, 708, 100);
    edInput_ = CreateEdit(hwnd_, t, L"", 28, 114, 586, 25, IDC_EDIT_INPUT, ES_READONLY);
    SetCueBanner(edInput_, L"Dönüştürmek istediğiniz video veya ses dosyasını seçin...");
    btnBrowseIn_ = CreateButton(hwnd_, t, L"Gözat...", 622, 113, 90, 27, IDC_BTN_BROWSE_IN);
    lblInfo_ = CreateLabel(hwnd_, t, L"Dosya bilgisi: Henüz dosya seçilmedi.", 28, 150, 684, 28, IDC_LBL_INFO, false);

    // 2. Conversion Settings
    CreateGroupBox(hwnd_, t, L" 2. Dönüştürme Formatı, Codec ve Kalite Ayarları ", 16, 200, 708, 192);

    CreateLabel(hwnd_, t, L"Hedef Format:", 28, 227, 108, 20, 0, true);
    cmbFormat_ = CreateCombo(hwnd_, t, 140, 223, 204, 240, IDC_CMB_FORMAT);
    const wchar_t* formats[] = {
        L"MP4 (Evrensel Video)",
        L"MKV (Matroska)",
        L"MOV (QuickTime)",
        L"AVI (MPEG-4 / Xvid)",
        L"WEBM (Web / VP9)",
        L"GIF (Hareketli Görsel)",
        L"MP3 (Sadece Ses Çıkar)",
        L"WAV (Kayıpsız Ses)",
        L"M4A (AAC Ses)"
    };
    for (auto* f : formats) SendMessageW(cmbFormat_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(f));
    SendMessageW(cmbFormat_, CB_SETCURSEL, 0, 0);

    CreateLabel(hwnd_, t, L"Video Codec:", 364, 227, 94, 20, 0, true);
    cmbCodec_ = CreateCombo(hwnd_, t, 462, 223, 250, 220, IDC_CMB_CODEC);
    const wchar_t* codecs[] = {
        L"Otomatik (Önerilen / GPU)",
        L"Kayıpsız Kopyala (Sadece Konteyner - Remux)",
        L"H.264 CPU (libx264)",
        L"H.264 NVIDIA GPU (h264_nvenc)",
        L"H.265 / HEVC CPU (libx265)",
        L"H.265 / HEVC NVIDIA GPU (hevc_nvenc)",
        L"VP9 (WebM - libvpx-vp9)"
    };
    for (auto* c : codecs) SendMessageW(cmbCodec_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c));
    SendMessageW(cmbCodec_, CB_SETCURSEL, 0, 0);

    CreateLabel(hwnd_, t, L"Kalite (CRF):", 28, 267, 108, 20, 0, true);
    cmbQuality_ = CreateCombo(hwnd_, t, 140, 263, 204, 160, IDC_CMB_QUALITY);
    const wchar_t* qualities[] = {
        L"Çok Yüksek Kalite (CRF 18)",
        L"Yüksek / Dengeli (CRF 21)",
        L"Orta / Küçük Boyut (CRF 25)",
        L"Kompakt / Web (CRF 29)"
    };
    for (auto* q : qualities) SendMessageW(cmbQuality_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(q));
    SendMessageW(cmbQuality_, CB_SETCURSEL, 1, 0);

    CreateLabel(hwnd_, t, L"Çözünürlük:", 364, 267, 94, 20, 0, true);
    cmbRes_ = CreateCombo(hwnd_, t, 462, 263, 250, 200, IDC_CMB_RES);
    const wchar_t* resolutions[] = {
        L"Orijinali Koru",
        L"3840x2160 (4K UHD)",
        L"1920x1080 (Full HD)",
        L"1280x720 (HD)",
        L"854x480 (SD)",
        L"640x360 (Küçük)"
    };
    for (auto* r : resolutions) SendMessageW(cmbRes_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(r));
    SendMessageW(cmbRes_, CB_SETCURSEL, 0, 0);

    CreateLabel(hwnd_, t, L"Kare Hızı (FPS):", 28, 307, 108, 20, 0, true);
    cmbFps_ = CreateCombo(hwnd_, t, 140, 303, 204, 180, IDC_CMB_FPS);
    const wchar_t* fpsList[] = {
        L"Orijinali Koru",
        L"60 FPS",
        L"30 FPS",
        L"25 FPS",
        L"24 FPS",
        L"15 FPS (GIF / Düşük Boyut)"
    };
    for (auto* fps : fpsList) SendMessageW(cmbFps_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(fps));
    SendMessageW(cmbFps_, CB_SETCURSEL, 0, 0);

    CreateLabel(hwnd_, t, L"Ses Ayarı:", 364, 307, 94, 20, 0, true);
    cmbAudio_ = CreateCombo(hwnd_, t, 462, 303, 250, 160, IDC_CMB_AUDIO);
    const wchar_t* audioList[] = {
        L"AAC 192 kbps (Önerilen)",
        L"AAC 128 kbps (Ekonomik)",
        L"Orijinali Kopyala (-c:a copy)",
        L"Sesi Kaldır (Sessiz Video)"
    };
    for (auto* a : audioList) SendMessageW(cmbAudio_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(a));
    SendMessageW(cmbAudio_, CB_SETCURSEL, 0, 0);

    lblHint_ = CreateLabel(hwnd_, t, L"", 28, 348, 684, 34, IDC_LBL_HINT, false);

    // 3. Output File
    CreateGroupBox(hwnd_, t, L" 3. Çıkış Dosyası ", 16, 402, 708, 66);
    edOutput_ = CreateEdit(hwnd_, t, L"", 28, 428, 586, 25, IDC_EDIT_OUTPUT);
    SetCueBanner(edOutput_, L"Çıkış dosyası seçilen formata göre otomatik oluşturulur...");
    btnBrowseOut_ = CreateButton(hwnd_, t, L"Seç...", 622, 427, 90, 27, IDC_BTN_BROWSE_OUT);

    // 4. Actions & Progress
    btnStart_   = CreateAccentButton(hwnd_, t, L"Dönüştürmeyi Başlat", 16, 480, 210, 38, IDC_BTN_START);
    btnCancel_  = CreateButton(hwnd_, t, L"İptal Et", 238, 480, 105, 38, IDC_BTN_CANCEL);
    btnOpenOut_ = CreateButton(hwnd_, t, L"Çıkışı Aç", 355, 480, 130, 38, IDC_BTN_OPEN_OUT);
    lblStatus_  = CreateLabel(hwnd_, t, L"Hazır", 498, 490, 226, 22, IDC_LBL_STATUS, true);

    EnableWindow(btnCancel_, FALSE);
    EnableWindow(btnOpenOut_, FALSE);

    progress_ = CreateProgress(hwnd_, t, 16, 528, 708, 20, IDC_PROGRESS);
    edLog_    = CreateLogBox(hwnd_, t, 16, 556, 708, 92, IDC_EDIT_LOG);

    UpdateOptionsUi();
    AppendLogLine(edLog_, L"Video Dönüştürme Modülü hazır. Bir video seçin veya pencereye sürükleyin.");
}

ConvertFormat ConvertWindow::SelectedFormat() const {
    int idx = static_cast<int>(SendMessageW(cmbFormat_, CB_GETCURSEL, 0, 0));
    if (idx < 0 || idx > static_cast<int>(ConvertFormat::M4A)) idx = 0;
    return static_cast<ConvertFormat>(idx);
}

VideoCodecChoice ConvertWindow::SelectedCodec() const {
    int idx = static_cast<int>(SendMessageW(cmbCodec_, CB_GETCURSEL, 0, 0));
    if (idx < 0 || idx > static_cast<int>(VideoCodecChoice::VP9)) idx = 0;
    return static_cast<VideoCodecChoice>(idx);
}

int ConvertWindow::SelectedFps() const {
    int idx = static_cast<int>(SendMessageW(cmbFps_, CB_GETCURSEL, 0, 0));
    switch (idx) {
        case 1: return 60;
        case 2: return 30;
        case 3: return 25;
        case 4: return 24;
        case 5: return 15;
        default: return 0;
    }
}

void ConvertWindow::UpdateOptionsUi() {
    auto env = GetCurrentFFmpegEnv();
    ConvertFormat fmt = SelectedFormat();
    VideoCodecChoice codec = SelectedCodec();
    bool audioOnly = IsAudioOnlyFormat(fmt);
    bool isGif = (fmt == ConvertFormat::GIF);
    bool isRemux = (!audioOnly && !isGif && codec == VideoCodecChoice::CopyStream);

    EnableWindow(cmbCodec_, (!audioOnly && !isGif) ? TRUE : FALSE);
    EnableWindow(cmbQuality_, (!audioOnly && !isGif && !isRemux) ? TRUE : FALSE);
    EnableWindow(cmbRes_, (!audioOnly && !isRemux) ? TRUE : FALSE);
    EnableWindow(cmbFps_, (!audioOnly && !isRemux) ? TRUE : FALSE);
    EnableWindow(cmbAudio_, (!audioOnly && !isGif) ? TRUE : FALSE);

    if (audioOnly) {
        SetControlText(lblHint_, L"İpucu: Sadece ses çıkarma modu aktif. Videonun ses kanalı seçilen ses formatına dönüştürülecek.");
    } else if (isGif) {
        SetControlText(lblHint_, L"İpucu: Yüksek kaliteli 2-aşamalı renk paleti (palettegen/paletteuse) ile pürüzsüz GIF oluşturulur.");
    } else if (isRemux) {
        SetControlText(lblHint_, L"İpucu: Kayıpsız Kopyalama (Remux) videoyu yeniden kodlamadan saniyeler içinde yeni konteynere aktarır (ör. MKV → MP4).");
    } else if (env.hasNvencH264) {
        SetControlText(lblHint_, L"★ NVIDIA NVENC donanım hızlandırma aktif! 'Otomatik' seçiliyse MP4/MKV/MOV dönüşümleri GPU ile çok hızlı yapılır.");
    } else {
        SetControlText(lblHint_, L"İpucu: 'Otomatik' seçeneği hedef formata göre en uyumlu ve hızlı kodlayıcıyı (H.264 / VP9 / MPEG-4) seçer.");
    }
}

void ConvertWindow::UpdateSuggestedOutput(bool forceUpdateExtOnly) {
    std::wstring ext = FormatExtension(SelectedFormat());
    if (forceUpdateExtOnly) {
        std::wstring curOut = TrimWide(GetControlText(edOutput_));
        if (!curOut.empty()) {
            std::filesystem::path p(curOut);
            p.replace_extension(ext);
            // Make sure it didn't collide with input path
            std::wstring inStr = TrimWide(GetControlText(edInput_));
            if (!inStr.empty() && AreSamePath(inStr, p.wstring())) {
                p = p.parent_path() / (p.stem().wstring() + L"_donusmus" + ext);
            }
            SetControlText(edOutput_, p.wstring());
            return;
        }
    }

    std::wstring inStr = TrimWide(GetControlText(edInput_));
    if (inStr.empty()) return;
    std::filesystem::path inPath(inStr);
    auto out = inPath.parent_path() / (inPath.stem().wstring() + L"_donusmus" + ext);
    SetControlText(edOutput_, out.wstring());
}

void ConvertWindow::SetRunningState(bool running) {
    BOOL en = running ? FALSE : TRUE;
    EnableWindow(btnBrowseIn_, en);
    EnableWindow(cmbFormat_, en);
    EnableWindow(edOutput_, en);
    EnableWindow(btnBrowseOut_, en);
    EnableWindow(btnStart_, en);
    EnableWindow(btnCancel_, running ? TRUE : FALSE);
    if (running) {
        EnableWindow(cmbCodec_, FALSE);
        EnableWindow(cmbQuality_, FALSE);
        EnableWindow(cmbRes_, FALSE);
        EnableWindow(cmbFps_, FALSE);
        EnableWindow(cmbAudio_, FALSE);
        EnableWindow(btnOpenOut_, FALSE);
    } else {
        UpdateOptionsUi();
    }
}

void ConvertWindow::StartProbe(const std::wstring& path) {
    SetControlText(edInput_, path);
    SetControlText(lblInfo_, L"Dosya analiz ediliyor (FFprobe)...");
    currentMedia_ = MediaInfo{};
    UpdateSuggestedOutput(false);

    if (probeThread_.joinable()) probeThread_.join();

    uint64_t seq = ++probeSeq_;
    probing_.store(true);
    auto env = GetCurrentFFmpegEnv();
    HWND targetHwnd = hwnd_;

    probeThread_ = std::thread([this, targetHwnd, path, env, seq]() {
        auto* payload = new ConvertProbeResult();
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

void ConvertWindow::OnStartConvert() {
    auto env = GetCurrentFFmpegEnv();
    if (!env.ffmpegFound) {
        MessageBoxW(hwnd_, L"FFmpeg bulunamadı! Lütfen ana pencereden ffmpeg.exe yolunu seçin.",
                    L"FFmpeg Bulunamadı", MB_OK | MB_ICONERROR);
        return;
    }

    ConvertOptions opts;
    opts.inputPath  = TrimWide(GetControlText(edInput_));
    opts.outputPath = TrimWide(GetControlText(edOutput_));
    opts.format     = SelectedFormat();
    opts.videoCodec = SelectedCodec();
    opts.quality    = static_cast<QualityPreset>(std::max(0, static_cast<int>(SendMessageW(cmbQuality_, CB_GETCURSEL, 0, 0))));
    opts.resolution = static_cast<ResolutionChoice>(std::max(0, static_cast<int>(SendMessageW(cmbRes_, CB_GETCURSEL, 0, 0))));
    opts.targetFps  = SelectedFps();
    opts.audio      = static_cast<AudioChoice>(std::max(0, static_cast<int>(SendMessageW(cmbAudio_, CB_GETCURSEL, 0, 0))));

    BuiltCommand cmd = BuildConvertCommand(opts, currentMedia_, env);
    if (!cmd.ok) {
        MessageBoxW(hwnd_, cmd.error.c_str(), L"Doğrulama Hatası", MB_OK | MB_ICONWARNING);
        return;
    }

    if (workerThread_.joinable()) workerThread_.join();

    SendMessageW(progress_, PBM_SETPOS, 0, 0);
    SetControlText(lblStatus_, L"Dönüştürülüyor... %0");
    AppendLogLine(edLog_, L"--- Başlatılıyor: " + cmd.description + L" ---");
    SetRunningState(true);

    HWND targetHwnd = hwnd_;
    workerThread_ = std::thread([this, targetHwnd, env, cmd]() {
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
            fin->message = L"Dönüştürme işlemi iptal edildi.";
        } else if (res.success) {
            wchar_t buf[128];
            std::swprintf(buf, 128, L"Dönüştürme tamamlandı! (%.2f saniye)", res.elapsedSec);
            fin->message = buf;
        } else {
            fin->message = L"Dönüştürme sırasında hata oluştu (Kod: " + std::to_wstring(res.exitCode) + L").";
        }

        if (IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_VX_FINISHED, res.success ? 1 : 0, reinterpret_cast<LPARAM>(fin));
        } else {
            delete fin;
        }
    });
}

void ConvertWindow::OnCancel() {
    if (runner_.IsRunning()) {
        SetControlText(lblStatus_, L"İptal ediliyor...");
        EnableWindow(btnCancel_, FALSE);
        runner_.Cancel();
    }
}

LRESULT ConvertWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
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
            PaintHeaderBanner(hdc, rc, theme_, kConvertAccent, VectorIconKind::Convert,
                              L"Video Dönüştürme Modülü",
                              L"MP4, MKV, MOV, AVI, WEBM, GIF, MP3/WAV/M4A — Kayıpsız Remux ve GPU hızlandırma");
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, TRANSPARENT);
            if (ctrl == lblInfo_) {
                SetTextColor(hdc, currentMedia_.valid ? RGB(109, 40, 217) : theme_.colMuted);
            } else if (ctrl == lblHint_) {
                SetTextColor(hdc, theme_.colMuted);
            } else if (ctrl == lblStatus_) {
                SetTextColor(hdc, kConvertAccent);
            } else {
                SetTextColor(hdc, theme_.colText);
            }
            return reinterpret_cast<LRESULT>(theme_.brBg);
        }

        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (dis && dis->CtlID == IDC_BTN_START) {
                DrawAccentButton(dis, theme_, kConvertAccent, kConvertAccentPress);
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
                        auto f = OpenSingleMediaDialog(hwnd_, L"Dönüştürülecek Dosyayı Seçin");
                        if (!f.empty()) StartProbe(f);
                        return 0;
                    }
                    case IDC_BTN_BROWSE_OUT: {
                        std::wstring ext = FormatExtension(SelectedFormat());
                        std::wstring defExt = ext.substr(1);
                        static const wchar_t kAllFilter[] =
                            L"MP4 Video (*.mp4)\0*.mp4\0MKV Video (*.mkv)\0*.mkv\0MOV Video (*.mov)\0*.mov\0"
                            L"AVI Video (*.avi)\0*.avi\0WEBM Video (*.webm)\0*.webm\0GIF Görsel (*.gif)\0*.gif\0"
                            L"MP3 Ses (*.mp3)\0*.mp3\0WAV Ses (*.wav)\0*.wav\0M4A Ses (*.m4a)\0*.m4a\0Tüm Dosyalar (*.*)\0*.*\0\0";
                        auto p = SaveMediaDialog(hwnd_, L"Dönüştürülen Dosyayı Kaydet", GetControlText(edOutput_), kAllFilter, defExt);
                        if (!p.empty()) SetControlText(edOutput_, p);
                        return 0;
                    }
                    case IDC_BTN_START:    OnStartConvert(); return 0;
                    case IDC_BTN_CANCEL:   OnCancel(); return 0;
                    case IDC_BTN_OPEN_OUT: OpenPathInExplorer(lastOutputPath_); return 0;
                }
            } else if (code == CBN_SELCHANGE) {
                if (id == IDC_CMB_FORMAT) {
                    UpdateOptionsUi();
                    UpdateSuggestedOutput(true);
                    return 0;
                } else if (id == IDC_CMB_CODEC) {
                    UpdateOptionsUi();
                    return 0;
                }
            }
            break;
        }

        case WM_VX_PROBE_DONE: {
            std::unique_ptr<ConvertProbeResult> res(reinterpret_cast<ConvertProbeResult*>(lParam));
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
                    std::swprintf(st, 128, L"Dönüştürülüyor... %%%.1f  (%ls)", p->percent, p->speed.c_str());
                } else {
                    std::swprintf(st, 128, L"Dönüştürülüyor... %%%.1f", p->percent);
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
                                L"Dönüştürme Başarılı", MB_OK | MB_ICONINFORMATION);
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
                                      L"Video dönüştürme işlemi devam ediyor.\nİptal edip pencereyi kapatmak istiyor musunuz?",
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
                PostMessageW(mainOwner_, WM_VX_CHILD_CLOSED, static_cast<WPARAM>(ModuleId::Convert), 0);
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace videox
