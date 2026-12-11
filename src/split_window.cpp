#include "split_window.h"

namespace videox {

namespace {

constexpr wchar_t kSplitClassName[] = L"VideoX_SplitWindow_Class";
constexpr COLORREF kSplitAccent      = RGB(2, 132, 199);
constexpr COLORREF kSplitAccentPress = RGB(3, 105, 161);

enum SplitCtrlId {
    IDC_EDIT_INPUT = 2001,
    IDC_BTN_BROWSE_IN,
    IDC_LBL_INFO,
    IDC_RAD_RANGE,
    IDC_RAD_EQDUR,
    IDC_RAD_EQPARTS,
    IDC_EDIT_START,
    IDC_EDIT_END,
    IDC_BTN_TO_END,
    IDC_LBL_PREVIEW,
    IDC_EDIT_SEG_DUR,
    IDC_EDIT_NUM_PARTS,
    IDC_LBL_SEG_HINT,
    IDC_CHK_FAST,
    IDC_CHK_GPU,
    IDC_EDIT_OUTPUT,
    IDC_BTN_BROWSE_OUT,
    IDC_BTN_START,
    IDC_BTN_CANCEL,
    IDC_BTN_OPEN_OUT,
    IDC_LBL_STATUS,
    IDC_PROGRESS,
    IDC_EDIT_LOG
};

struct SplitProbeResult {
    uint64_t seq = 0;
    MediaInfo info;
};

} // namespace

SplitWindow::SplitWindow(HWND mainOwner) : mainOwner_(mainOwner) {}

SplitWindow::~SplitWindow() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    theme_.Destroy();
}

bool SplitWindow::Show() {
    if (IsOpen()) {
        Focus();
        return true;
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &SplitWindow::StaticWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kSplitClassName;
    RegisterClassExW(&wc);

    int dpi = GetWindowDpiSafe(mainOwner_);
    theme_.Init(dpi);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = {0, 0, theme_.S(740), theme_.S(650)};
    AdjustWindowRectEx(&rc, style, FALSE, WS_EX_ACCEPTFILES);

    hwnd_ = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        kSplitClassName,
        L"VideoX Studio — Video Bölme Modülü",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return false;

    CenterWindowOnWorkArea(hwnd_, -30, -20);
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    return true;
}

void SplitWindow::Focus() {
    if (!IsOpen()) return;
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void SplitWindow::ForceCancelAndClose() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    if (IsOpen()) DestroyWindow(hwnd_);
}

LRESULT CALLBACK SplitWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SplitWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<SplitWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SplitWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void SplitWindow::CreateControls() {
    const auto& t = theme_;
    auto env = GetCurrentFFmpegEnv();

    // 1. Source Video
    CreateGroupBox(hwnd_, t, L" 1. Kaynak Video (Dosyayı bu pencereye sürükleyip bırakabilirsiniz) ", 16, 90, 708, 100);
    edInput_ = CreateEdit(hwnd_, t, L"", 28, 114, 586, 25, IDC_EDIT_INPUT, ES_READONLY);
    SetCueBanner(edInput_, L"Bölmek istediğiniz video dosyasını seçin veya sürükleyin...");
    btnBrowseIn_ = CreateButton(hwnd_, t, L"Gözat...", 622, 113, 90, 27, IDC_BTN_BROWSE_IN);
    lblInfo_ = CreateLabel(hwnd_, t, L"Video bilgisi: Henüz dosya seçilmedi.", 28, 150, 684, 28, IDC_LBL_INFO, false);

    // 2. Split Mode & Options
    CreateGroupBox(hwnd_, t, L" 2. Bölme Yöntemi ve Hız Ayarları ", 16, 202, 708, 182);
    radRange_   = CreateRadio(hwnd_, t, L"Aralık Kes (Başlangıç – Bitiş)", 28, 226, 225, 22, IDC_RAD_RANGE, true);
    radEqDur_   = CreateRadio(hwnd_, t, L"Eşit Süreli Parçalara Böl", 265, 226, 210, 22, IDC_RAD_EQDUR);
    radEqParts_ = CreateRadio(hwnd_, t, L"Eşit Sayıda Parçaya Böl", 488, 226, 220, 22, IDC_RAD_EQPARTS);
    SendMessageW(radRange_, BM_SETCHECK, BST_CHECKED, 0);

    // Range inputs
    CreateLabel(hwnd_, t, L"Başlangıç:", 28, 262, 74, 20, 0, true);
    edStart_ = CreateEdit(hwnd_, t, L"00:00:00", 104, 259, 98, 24, IDC_EDIT_START);
    CreateLabel(hwnd_, t, L"Bitiş:", 216, 262, 42, 20, 0, true);
    edEnd_ = CreateEdit(hwnd_, t, L"00:00:30", 260, 259, 98, 24, IDC_EDIT_END);
    btnToEnd_ = CreateButton(hwnd_, t, L"Sona Kadar", 368, 258, 94, 26, IDC_BTN_TO_END);
    lblPreview_ = CreateLabel(hwnd_, t, L"Kesilecek süre: 00:00:30", 476, 262, 236, 20, IDC_LBL_PREVIEW, false);

    // Multi-part inputs
    CreateLabel(hwnd_, t, L"Parça Süresi (sn / dk:sn):", 28, 300, 158, 20, 0, true);
    edSegDur_ = CreateEdit(hwnd_, t, L"60", 190, 297, 92, 24, IDC_EDIT_SEG_DUR);
    CreateLabel(hwnd_, t, L"Parça Sayısı:", 306, 300, 88, 20, 0, true);
    edNumParts_ = CreateEdit(hwnd_, t, L"2", 398, 297, 68, 24, IDC_EDIT_NUM_PARTS, ES_NUMBER);
    lblSegHint_ = CreateLabel(hwnd_, t, L"Örn: 60 veya 05:00  |  En az 2 parça", 480, 300, 232, 20, IDC_LBL_SEG_HINT, false);

    // Fast copy / GPU
    chkFast_ = CreateCheckbox(hwnd_, t, L"Hızlı Mod — Kayıpsız Kopyalama (-c copy, anında işler)", 28, 342, 390, 22, IDC_CHK_FAST);
    SendMessageW(chkFast_, BM_SETCHECK, BST_CHECKED, 0);

    chkGpu_ = CreateCheckbox(hwnd_, t, L"NVIDIA GPU Hızlandırma (Kare hassas modda)", 424, 342, 290, 22, IDC_CHK_GPU);
    SendMessageW(chkGpu_, BM_SETCHECK, env.hasNvencH264 ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(chkGpu_, env.hasNvencH264 ? TRUE : FALSE);

    // 3. Output location
    CreateGroupBox(hwnd_, t, L" 3. Çıkış Dosyası / Klasörü ", 16, 396, 708, 66);
    edOutput_ = CreateEdit(hwnd_, t, L"", 28, 422, 586, 25, IDC_EDIT_OUTPUT);
    SetCueBanner(edOutput_, L"Çıkış dosyası veya klasörü otomatik önerilir...");
    btnBrowseOut_ = CreateButton(hwnd_, t, L"Seç...", 622, 421, 90, 27, IDC_BTN_BROWSE_OUT);

    // 4. Action Buttons & Progress
    btnStart_   = CreateAccentButton(hwnd_, t, L"Videoyu Böl", 16, 476, 200, 38, IDC_BTN_START);
    btnCancel_  = CreateButton(hwnd_, t, L"İptal Et", 228, 476, 105, 38, IDC_BTN_CANCEL);
    btnOpenOut_ = CreateButton(hwnd_, t, L"Çıkışı Aç", 345, 476, 130, 38, IDC_BTN_OPEN_OUT);
    lblStatus_  = CreateLabel(hwnd_, t, L"Hazır", 488, 486, 236, 22, IDC_LBL_STATUS, true);

    EnableWindow(btnCancel_, FALSE);
    EnableWindow(btnOpenOut_, FALSE);

    progress_ = CreateProgress(hwnd_, t, 16, 524, 708, 20, IDC_PROGRESS);
    edLog_    = CreateLogBox(hwnd_, t, 16, 552, 708, 86, IDC_EDIT_LOG);

    UpdateModeUi();
    AppendLogLine(edLog_, L"Video Bölme Modülü hazır. Bir video seçin veya pencereye sürükleyin.");
}

void SplitWindow::UpdateModeUi() {
    bool isRange   = (SendMessageW(radRange_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool isEqDur   = (SendMessageW(radEqDur_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool isEqParts = (SendMessageW(radEqParts_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool fastCopy  = (SendMessageW(chkFast_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    EnableWindow(edStart_, isRange ? TRUE : FALSE);
    EnableWindow(edEnd_, isRange ? TRUE : FALSE);
    EnableWindow(btnToEnd_, isRange ? TRUE : FALSE);
    EnableWindow(edSegDur_, isEqDur ? TRUE : FALSE);
    EnableWindow(edNumParts_, isEqParts ? TRUE : FALSE);

    auto env = GetCurrentFFmpegEnv();
    EnableWindow(chkGpu_, (!fastCopy && env.hasNvencH264) ? TRUE : FALSE);

    UpdateRangePreview();
    UpdateSuggestedOutput();
}

void SplitWindow::UpdateRangePreview() {
    bool isRange = (SendMessageW(radRange_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (!isRange) {
        if (currentMedia_.valid && currentMedia_.durationSec > 0.0) {
            if (SendMessageW(radEqDur_, BM_GETCHECK, 0, 0) == BST_CHECKED) {
                double seg = 0;
                if (ParseTimestamp(GetControlText(edSegDur_), seg) && seg >= 1.0) {
                    int est = static_cast<int>(std::ceil(currentMedia_.durationSec / seg));
                    SetControlText(lblPreview_, L"Tahmini parça: ~" + std::to_wstring(est) + L" adet");
                    return;
                }
            } else {
                int n = _wtoi(GetControlText(edNumParts_).c_str());
                if (n >= 2) {
                    double partDur = currentMedia_.durationSec / static_cast<double>(n);
                    SetControlText(lblPreview_, L"Her parça ~" + FormatDuration(partDur, false));
                    return;
                }
            }
        }
        SetControlText(lblPreview_, L"Çoklu parça modu seçili");
        return;
    }

    double s = 0, e = 0;
    if (ParseTimestamp(GetControlText(edStart_), s) && ParseTimestamp(GetControlText(edEnd_), e) && e > s) {
        SetControlText(lblPreview_, L"Kesilecek süre: " + FormatDuration(e - s, true));
    } else {
        SetControlText(lblPreview_, L"Geçerli aralık girin (ör. 00:00:10)");
    }
}

void SplitWindow::UpdateSuggestedOutput() {
    std::wstring inPathStr = TrimWide(GetControlText(edInput_));
    if (inPathStr.empty()) return;

    std::filesystem::path p(inPathStr);
    bool isRange = (SendMessageW(radRange_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool fastCopy = (SendMessageW(chkFast_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    if (isRange) {
        std::wstring ext = fastCopy ? p.extension().wstring() : L".mp4";
        if (ext.empty()) ext = L".mp4";
        auto out = p.parent_path() / (p.stem().wstring() + L"_kesilmis" + ext);
        SetControlText(edOutput_, out.wstring());
    } else {
        auto outDir = p.parent_path() / (p.stem().wstring() + L"_parcalar");
        SetControlText(edOutput_, outDir.wstring());
    }
}

void SplitWindow::SetRunningState(bool running) {
    BOOL en = running ? FALSE : TRUE;
    EnableWindow(btnBrowseIn_, en);
    EnableWindow(radRange_, en);
    EnableWindow(radEqDur_, en);
    EnableWindow(radEqParts_, en);
    EnableWindow(chkFast_, en);
    EnableWindow(edOutput_, en);
    EnableWindow(btnBrowseOut_, en);
    EnableWindow(btnStart_, en);
    EnableWindow(btnCancel_, running ? TRUE : FALSE);

    if (!running) {
        UpdateModeUi();
    } else {
        EnableWindow(edStart_, FALSE);
        EnableWindow(edEnd_, FALSE);
        EnableWindow(btnToEnd_, FALSE);
        EnableWindow(edSegDur_, FALSE);
        EnableWindow(edNumParts_, FALSE);
        EnableWindow(chkGpu_, FALSE);
        EnableWindow(btnOpenOut_, FALSE);
    }
}

void SplitWindow::StartProbe(const std::wstring& path) {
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
        auto* payload = new SplitProbeResult();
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

void SplitWindow::OnStartSplit() {
    auto env = GetCurrentFFmpegEnv();
    if (!env.ffmpegFound) {
        MessageBoxW(hwnd_, L"FFmpeg bulunamadı! Lütfen ana pencereden ffmpeg.exe yolunu seçin.",
                    L"FFmpeg Bulunamadı", MB_OK | MB_ICONERROR);
        return;
    }

    SplitOptions opts;
    opts.inputPath  = TrimWide(GetControlText(edInput_));
    opts.outputPath = TrimWide(GetControlText(edOutput_));
    opts.fastCopy   = (SendMessageW(chkFast_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.useGpu     = (SendMessageW(chkGpu_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    if (SendMessageW(radRange_, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        opts.mode = SplitMode::Range;
        if (!ParseTimestamp(GetControlText(edStart_), opts.startSec) ||
            !ParseTimestamp(GetControlText(edEnd_), opts.endSec)) {
            MessageBoxW(hwnd_, L"Başlangıç veya bitiş zamanı geçersiz!\nÖrnek formatlar: 00:01:30, 01:30 veya 90",
                        L"Geçersiz Zaman", MB_OK | MB_ICONWARNING);
            return;
        }
    } else if (SendMessageW(radEqDur_, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        opts.mode = SplitMode::EqualDuration;
        if (!ParseTimestamp(GetControlText(edSegDur_), opts.segmentSec)) {
            MessageBoxW(hwnd_, L"Geçerli bir parça süresi girin (ör. 60 veya 02:00).",
                        L"Geçersiz Süre", MB_OK | MB_ICONWARNING);
            return;
        }
    } else {
        opts.mode = SplitMode::EqualParts;
        opts.numParts = _wtoi(GetControlText(edNumParts_).c_str());
    }

    BuiltCommand cmd = BuildSplitCommand(opts, currentMedia_, env);
    if (!cmd.ok) {
        MessageBoxW(hwnd_, cmd.error.c_str(), L"Doğrulama Hatası", MB_OK | MB_ICONWARNING);
        return;
    }

    if (workerThread_.joinable()) workerThread_.join();

    SendMessageW(progress_, PBM_SETPOS, 0, 0);
    SetControlText(lblStatus_, L"İşleniyor... %0");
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
            fin->message = L"İşlem kullanıcı tarafından iptal edildi.";
        } else if (res.success) {
            wchar_t buf[128];
            std::swprintf(buf, 128, L"Bölme tamamlandı! (%.2f saniye)", res.elapsedSec);
            fin->message = buf;
        } else {
            fin->message = L"Bölme sırasında hata oluştu (Kod: " + std::to_wstring(res.exitCode) + L").";
        }

        if (IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_VX_FINISHED, res.success ? 1 : 0, reinterpret_cast<LPARAM>(fin));
        } else {
            delete fin;
        }
    });
}

void SplitWindow::OnCancel() {
    if (runner_.IsRunning()) {
        SetControlText(lblStatus_, L"İptal ediliyor...");
        EnableWindow(btnCancel_, FALSE);
        runner_.Cancel();
    }
}

LRESULT SplitWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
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
            PaintHeaderBanner(hdc, rc, theme_, kSplitAccent, VectorIconKind::Split,
                              L"Video Bölme Modülü",
                              L"Kayıpsız anında kesme, eşit süreli veya eşit sayılı parçalara ayırma");
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, TRANSPARENT);
            if (ctrl == lblInfo_) {
                SetTextColor(hdc, currentMedia_.valid ? RGB(3, 105, 161) : theme_.colMuted);
            } else if (ctrl == lblStatus_) {
                SetTextColor(hdc, kSplitAccent);
            } else {
                SetTextColor(hdc, theme_.colText);
            }
            return reinterpret_cast<LRESULT>(theme_.brBg);
        }

        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (dis && dis->CtlID == IDC_BTN_START) {
                DrawAccentButton(dis, theme_, kSplitAccent, kSplitAccentPress);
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
                        auto f = OpenSingleMediaDialog(hwnd_, L"Bölünecek Video Dosyasını Seçin");
                        if (!f.empty()) StartProbe(f);
                        return 0;
                    }
                    case IDC_BTN_BROWSE_OUT: {
                        bool isRange = (SendMessageW(radRange_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                        if (isRange) {
                            static const wchar_t kSaveFilter[] =
                                L"MP4 Video (*.mp4)\0*.mp4\0MKV Video (*.mkv)\0*.mkv\0MOV Video (*.mov)\0*.mov\0Tüm Dosyalar (*.*)\0*.*\0\0";
                            auto p = SaveMediaDialog(hwnd_, L"Kesilen Videoyu Kaydet", GetControlText(edOutput_), kSaveFilter, L"mp4");
                            if (!p.empty()) SetControlText(edOutput_, p);
                        } else {
                            auto d = BrowseFolderDialog(hwnd_, L"Parçaların Kaydedileceği Klasörü Seçin", GetControlText(edOutput_));
                            if (!d.empty()) SetControlText(edOutput_, d);
                        }
                        return 0;
                    }
                    case IDC_RAD_RANGE:
                    case IDC_RAD_EQDUR:
                    case IDC_RAD_EQPARTS:
                    case IDC_CHK_FAST:
                        UpdateModeUi();
                        return 0;
                    case IDC_BTN_TO_END:
                        if (currentMedia_.valid && currentMedia_.durationSec > 0.0) {
                            SetControlText(edEnd_, FormatDuration(currentMedia_.durationSec, true));
                            UpdateRangePreview();
                        }
                        return 0;
                    case IDC_BTN_START:
                        OnStartSplit();
                        return 0;
                    case IDC_BTN_CANCEL:
                        OnCancel();
                        return 0;
                    case IDC_BTN_OPEN_OUT:
                        OpenPathInExplorer(lastOutputPath_);
                        return 0;
                }
            } else if (code == EN_CHANGE) {
                if (id == IDC_EDIT_START || id == IDC_EDIT_END || id == IDC_EDIT_SEG_DUR || id == IDC_EDIT_NUM_PARTS) {
                    UpdateRangePreview();
                }
            }
            break;
        }

        case WM_VX_PROBE_DONE: {
            std::unique_ptr<SplitProbeResult> res(reinterpret_cast<SplitProbeResult*>(lParam));
            if (res && res->seq == probeSeq_.load()) {
                currentMedia_ = res->info;
                SetControlText(lblInfo_, currentMedia_.SummaryText());
                if (currentMedia_.valid && currentMedia_.durationSec > 0.0) {
                    SetControlText(edStart_, L"00:00:00");
                    SetControlText(edEnd_, FormatDuration(currentMedia_.durationSec, true));
                    AppendLogLine(edLog_, L"Yüklendi: " + std::filesystem::path(currentMedia_.filePath).filename().wstring() +
                                  L" (" + FormatDuration(currentMedia_.durationSec, true) + L")");
                } else {
                    AppendLogLine(edLog_, L"Uyarı: " + currentMedia_.error);
                }
                UpdateRangePreview();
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
                    std::swprintf(st, 128, L"İşleniyor... %%%.1f  (%ls)", p->percent, p->speed.c_str());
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
                                L"İşlem Başarılı", MB_OK | MB_ICONINFORMATION);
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
                                      L"Video bölme işlemi devam ediyor.\nİptal edip pencereyi kapatmak istiyor musunuz?",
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
                PostMessageW(mainOwner_, WM_VX_CHILD_CLOSED, static_cast<WPARAM>(ModuleId::Split), 0);
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace videox
