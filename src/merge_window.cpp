#include "merge_window.h"

namespace videox {

namespace {

constexpr wchar_t kMergeClassName[]  = L"VideoX_MergeWindow_Class";
constexpr COLORREF kMergeAccent      = RGB(5, 150, 105);
constexpr COLORREF kMergeAccentPress = RGB(4, 120, 87);

enum MergeCtrlId {
    IDC_LV_FILES = 3001,
    IDC_BTN_ADD,
    IDC_BTN_UP,
    IDC_BTN_DOWN,
    IDC_BTN_REMOVE,
    IDC_BTN_CLEAR,
    IDC_LBL_COMPAT,
    IDC_RAD_FAST,
    IDC_RAD_COMPAT,
    IDC_CMB_RES,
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

struct MergeProbeBatch {
    std::vector<MediaInfo> probed;
};

} // namespace

MergeWindow::MergeWindow(HWND mainOwner) : mainOwner_(mainOwner) {}

MergeWindow::~MergeWindow() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    theme_.Destroy();
}

bool MergeWindow::Show() {
    if (IsOpen()) {
        Focus();
        return true;
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MergeWindow::StaticWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kMergeClassName;
    RegisterClassExW(&wc);

    int dpi = GetWindowDpiSafe(mainOwner_);
    theme_.Init(dpi);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = {0, 0, theme_.S(760), theme_.S(670)};
    AdjustWindowRectEx(&rc, style, FALSE, WS_EX_ACCEPTFILES);

    hwnd_ = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        kMergeClassName,
        L"VideoX Studio — Video Birleştirme Modülü",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return false;

    CenterWindowOnWorkArea(hwnd_, 0, 10);
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    return true;
}

void MergeWindow::Focus() {
    if (!IsOpen()) return;
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void MergeWindow::ForceCancelAndClose() {
    runner_.Cancel();
    if (workerThread_.joinable()) workerThread_.join();
    if (probeThread_.joinable()) probeThread_.join();
    if (IsOpen()) DestroyWindow(hwnd_);
}

LRESULT CALLBACK MergeWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MergeWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MergeWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MergeWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void MergeWindow::CreateControls() {
    const auto& t = theme_;
    auto env = GetCurrentFFmpegEnv();

    // 1. Video List
    CreateGroupBox(hwnd_, t, L" 1. Birleştirilecek Videolar (Dosyaları sürükleyip bırakabilir, sırayı düzenleyebilirsiniz) ", 16, 90, 728, 222);

    lvFiles_ = CreateWindowExW(
        WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL,
        t.S(28), t.S(114), t.S(578), t.S(162),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LV_FILES)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(lvFiles_, WM_SETFONT, reinterpret_cast<WPARAM>(t.fontNormal), TRUE);
    ListView_SetExtendedListViewStyle(lvFiles_, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);

    auto addCol = [&](int idx, const wchar_t* text, int width) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.pszText = const_cast<wchar_t*>(text);
        col.cx = t.S(width);
        col.iSubItem = idx;
        ListView_InsertColumn(lvFiles_, idx, &col);
    };
    addCol(0, L"#", 32);
    addCol(1, L"Dosya Adı", 220);
    addCol(2, L"Süre", 74);
    addCol(3, L"Çözünürlük", 112);
    addCol(4, L"Codec", 64);
    addCol(5, L"Boyut", 68);

    btnAdd_    = CreateButton(hwnd_, t, L"+ Video Ekle...", 616, 114, 116, 28, IDC_BTN_ADD);
    btnUp_     = CreateButton(hwnd_, t, L"▲ Yukarı Taşı",  616, 148, 116, 28, IDC_BTN_UP);
    btnDown_   = CreateButton(hwnd_, t, L"▼ Aşağı Taşı",   616, 182, 116, 28, IDC_BTN_DOWN);
    btnRemove_ = CreateButton(hwnd_, t, L"Seçiliyi Kaldır", 616, 216, 116, 28, IDC_BTN_REMOVE);
    btnClear_  = CreateButton(hwnd_, t, L"Listeyi Temizle", 616, 250, 116, 26, IDC_BTN_CLEAR);

    lblCompat_ = CreateLabel(hwnd_, t, L"Birleştirme için en az 2 video ekleyin.", 28, 284, 704, 20, IDC_LBL_COMPAT, true);

    // 2. Merge Mode
    CreateGroupBox(hwnd_, t, L" 2. Birleştirme Yöntemi ve Uyumluluk Ayarları ", 16, 322, 728, 102);
    radFast_   = CreateRadio(hwnd_, t, L"Hızlı Birleştirme (Kayıpsız -c copy — Aynı formatta anında)", 28, 346, 358, 22, IDC_RAD_FAST, true);
    radCompat_ = CreateRadio(hwnd_, t, L"Uyumlu Birleştirme (Farklı boyut/codec/ses için)", 392, 346, 342, 22, IDC_RAD_COMPAT);
    SendMessageW(radFast_, BM_SETCHECK, BST_CHECKED, 0);

    CreateLabel(hwnd_, t, L"Hedef Çözünürlük:", 28, 386, 118, 20, 0, true);
    cmbRes_ = CreateCombo(hwnd_, t, 150, 382, 215, 160, IDC_CMB_RES);
    SendMessageW(cmbRes_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Otomatik (İlk Video Boyutu)"));
    SendMessageW(cmbRes_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1920x1080 (Full HD)"));
    SendMessageW(cmbRes_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1280x720 (HD)"));
    SendMessageW(cmbRes_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"854x480 (SD)"));
    SendMessageW(cmbRes_, CB_SETCURSEL, 0, 0);

    chkGpu_ = CreateCheckbox(hwnd_, t, L"NVIDIA GPU Hızlandırma (Uyumlu modda)", 392, 384, 330, 22, IDC_CHK_GPU);
    SendMessageW(chkGpu_, BM_SETCHECK, env.hasNvencH264 ? BST_CHECKED : BST_UNCHECKED, 0);

    // 3. Output File
    CreateGroupBox(hwnd_, t, L" 3. Çıkış Dosyası ", 16, 434, 728, 64);
    edOutput_ = CreateEdit(hwnd_, t, L"", 28, 458, 606, 25, IDC_EDIT_OUTPUT);
    SetCueBanner(edOutput_, L"Birleştirilmiş video çıkış yolu otomatik önerilir...");
    btnBrowseOut_ = CreateButton(hwnd_, t, L"Seç...", 642, 457, 90, 27, IDC_BTN_BROWSE_OUT);

    // 4. Actions & Progress
    btnStart_   = CreateAccentButton(hwnd_, t, L"Videoları Birleştir", 16, 510, 210, 38, IDC_BTN_START);
    btnCancel_  = CreateButton(hwnd_, t, L"İptal Et", 238, 510, 105, 38, IDC_BTN_CANCEL);
    btnOpenOut_ = CreateButton(hwnd_, t, L"Çıkışı Aç", 355, 510, 130, 38, IDC_BTN_OPEN_OUT);
    lblStatus_  = CreateLabel(hwnd_, t, L"Hazır", 498, 520, 246, 22, IDC_LBL_STATUS, true);

    EnableWindow(btnCancel_, FALSE);
    EnableWindow(btnOpenOut_, FALSE);

    progress_ = CreateProgress(hwnd_, t, 16, 558, 728, 20, IDC_PROGRESS);
    edLog_    = CreateLogBox(hwnd_, t, 16, 586, 728, 74, IDC_EDIT_LOG);

    UpdateModeUi();
    AppendLogLine(edLog_, L"Video Birleştirme Modülü hazır. Birden fazla video ekleyin veya pencereye sürükleyin.");
}

void MergeWindow::UpdateModeUi() {
    bool isCompat = (SendMessageW(radCompat_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    auto env = GetCurrentFFmpegEnv();
    EnableWindow(cmbRes_, isCompat ? TRUE : FALSE);
    EnableWindow(chkGpu_, (isCompat && env.hasNvencH264) ? TRUE : FALSE);
}

void MergeWindow::UpdateSuggestedOutput() {
    if (clips_.empty()) return;
    if (!TrimWide(GetControlText(edOutput_)).empty()) return;
    std::filesystem::path first(clips_[0].filePath);
    std::wstring ext = first.extension().wstring();
    if (ext.empty()) ext = L".mp4";
    auto suggested = first.parent_path() / (first.stem().wstring() + L"_birlesik" + ext);
    SetControlText(edOutput_, suggested.wstring());
}

void MergeWindow::RefreshListView(int selectIndex) {
    ListView_DeleteAllItems(lvFiles_);
    for (size_t i = 0; i < clips_.size(); ++i) {
        const auto& c = clips_[i];
        std::wstring idxStr = std::to_wstring(i + 1);
        std::wstring fname  = std::filesystem::path(c.filePath).filename().wstring();
        std::wstring durStr = c.valid ? FormatDuration(c.durationSec, false) : L"Hata";
        std::wstring resStr = c.valid ? c.ResolutionText() : L"-";
        std::wstring codStr = c.valid ? (c.videoCodec + (c.hasAudio ? (L"/" + c.audioCodec) : L"/sessiz")) : L"-";
        std::wstring szStr  = FormatFileSize(c.fileSizeBytes);

        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(idxStr.c_str());
        int row = ListView_InsertItem(lvFiles_, &item);
        ListView_SetItemText(lvFiles_, row, 1, const_cast<wchar_t*>(fname.c_str()));
        ListView_SetItemText(lvFiles_, row, 2, const_cast<wchar_t*>(durStr.c_str()));
        ListView_SetItemText(lvFiles_, row, 3, const_cast<wchar_t*>(resStr.c_str()));
        ListView_SetItemText(lvFiles_, row, 4, const_cast<wchar_t*>(codStr.c_str()));
        ListView_SetItemText(lvFiles_, row, 5, const_cast<wchar_t*>(szStr.c_str()));
    }
    if (selectIndex >= 0 && selectIndex < static_cast<int>(clips_.size())) {
        ListView_SetItemState(lvFiles_, selectIndex, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(lvFiles_, selectIndex, FALSE);
    }
    UpdateCompatibilityBanner();
    UpdateSuggestedOutput();
}

void MergeWindow::UpdateCompatibilityBanner() {
    lastCompat_ = CheckMergeCompatibility(clips_);
    double totalDur = 0.0;
    for (const auto& c : clips_) totalDur += c.durationSec;

    std::wstring text = lastCompat_.summary;
    if (clips_.size() >= 2) {
        text += L"  |  Toplam: " + FormatDuration(totalDur, false);
    }
    SetControlText(lblCompat_, text);
    InvalidateRect(lblCompat_, nullptr, TRUE);
}

void MergeWindow::AddFilesAsync(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return;
    if (probeThread_.joinable()) probeThread_.join();

    probing_.store(true);
    SetControlText(lblStatus_, L"Videolar analiz ediliyor...");
    auto env = GetCurrentFFmpegEnv();
    HWND targetHwnd = hwnd_;

    probeThread_ = std::thread([this, targetHwnd, paths, env]() {
        auto* batch = new MergeProbeBatch();
        for (const auto& p : paths) {
            batch->probed.push_back(ProbeMedia(p, env));
        }
        probing_.store(false);
        if (IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_VX_PROBE_DONE, 0, reinterpret_cast<LPARAM>(batch));
        } else {
            delete batch;
        }
    });
}

void MergeWindow::MoveSelected(int delta) {
    int sel = ListView_GetNextItem(lvFiles_, -1, LVNI_SELECTED);
    if (sel < 0) return;
    int target = sel + delta;
    if (target < 0 || target >= static_cast<int>(clips_.size())) return;
    std::swap(clips_[static_cast<size_t>(sel)], clips_[static_cast<size_t>(target)]);
    RefreshListView(target);
}

void MergeWindow::RemoveSelected() {
    int sel = ListView_GetNextItem(lvFiles_, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= static_cast<int>(clips_.size())) return;
    clips_.erase(clips_.begin() + sel);
    int nextSel = std::min(sel, static_cast<int>(clips_.size()) - 1);
    RefreshListView(nextSel);
}

void MergeWindow::SetRunningState(bool running) {
    BOOL en = running ? FALSE : TRUE;
    EnableWindow(lvFiles_, en);
    EnableWindow(btnAdd_, en);
    EnableWindow(btnUp_, en);
    EnableWindow(btnDown_, en);
    EnableWindow(btnRemove_, en);
    EnableWindow(btnClear_, en);
    EnableWindow(radFast_, en);
    EnableWindow(radCompat_, en);
    EnableWindow(edOutput_, en);
    EnableWindow(btnBrowseOut_, en);
    EnableWindow(btnStart_, en);
    EnableWindow(btnCancel_, running ? TRUE : FALSE);
    if (running) {
        EnableWindow(cmbRes_, FALSE);
        EnableWindow(chkGpu_, FALSE);
        EnableWindow(btnOpenOut_, FALSE);
    } else {
        UpdateModeUi();
    }
}

void MergeWindow::OnStartMerge() {
    auto env = GetCurrentFFmpegEnv();
    if (!env.ffmpegFound) {
        MessageBoxW(hwnd_, L"FFmpeg bulunamadı! Lütfen ana pencereden ffmpeg.exe yolunu seçin.",
                    L"FFmpeg Bulunamadı", MB_OK | MB_ICONERROR);
        return;
    }
    if (clips_.size() < 2) {
        MessageBoxW(hwnd_, L"Birleştirmek için en az 2 video dosyası eklemelisiniz.",
                    L"Yetersiz Video", MB_OK | MB_ICONWARNING);
        return;
    }

    MergeOptions opts;
    for (const auto& c : clips_) opts.inputPaths.push_back(c.filePath);
    opts.outputPath = TrimWide(GetControlText(edOutput_));
    bool fastSelected = (SendMessageW(radFast_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    // Smart safety net: if clips are heterogeneous and user left FastCopy selected, offer one-click switch!
    if (fastSelected && !lastCompat_.fastCopySafe) {
        int ans = MessageBoxW(
            hwnd_,
            L"Eklediğiniz videolarda farklı çözünürlük, codec veya ses özellikleri tespit edildi.\n\n"
            L"Hızlı Kayıpsız Mod (-c copy) farklı formatlarda senkron kayması veya hata üretebilir.\n\n"
            L"'Uyumlu Birleştirme (Yeniden Kodla)' moduna otomatik geçilerek hatasız birleştirilsin mi?\n"
            L"(Evet = Uyumlu Mod  |  Hayır = Yine de Hızlı Mod  |  İptal = Vazgeç)",
            L"Uyumluluk Uyarısı",
            MB_YESNOCANCEL | MB_ICONWARNING);
        if (ans == IDCANCEL) return;
        if (ans == IDYES) {
            SendMessageW(radFast_, BM_SETCHECK, BST_UNCHECKED, 0);
            SendMessageW(radCompat_, BM_SETCHECK, BST_CHECKED, 0);
            UpdateModeUi();
            fastSelected = false;
        }
    }

    opts.mode = fastSelected ? MergeMode::FastCopy : MergeMode::CompatibleReencode;
    opts.targetRes = static_cast<MergeTargetRes>(std::max(0, static_cast<int>(SendMessageW(cmbRes_, CB_GETCURSEL, 0, 0))));
    opts.useGpu = (SendMessageW(chkGpu_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.crf = 21;

    BuiltCommand cmd = BuildMergeCommand(opts, clips_, env);
    if (!cmd.ok) {
        MessageBoxW(hwnd_, cmd.error.c_str(), L"Doğrulama Hatası", MB_OK | MB_ICONWARNING);
        return;
    }

    if (workerThread_.joinable()) workerThread_.join();

    SendMessageW(progress_, PBM_SETPOS, 0, 0);
    SetControlText(lblStatus_, L"Birleştiriliyor... %0");
    AppendLogLine(edLog_, L"--- Başlatılıyor: " + cmd.description + L" (" + std::to_wstring(clips_.size()) + L" video) ---");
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
            fin->message = L"Birleştirme işlemi iptal edildi.";
        } else if (res.success) {
            wchar_t buf[128];
            std::swprintf(buf, 128, L"Birleştirme tamamlandı! (%.2f saniye)", res.elapsedSec);
            fin->message = buf;
        } else {
            fin->message = L"Birleştirme sırasında hata oluştu (Kod: " + std::to_wstring(res.exitCode) + L").";
        }

        if (IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_VX_FINISHED, res.success ? 1 : 0, reinterpret_cast<LPARAM>(fin));
        } else {
            delete fin;
        }
    });
}

void MergeWindow::OnCancel() {
    if (runner_.IsRunning()) {
        SetControlText(lblStatus_, L"İptal ediliyor...");
        EnableWindow(btnCancel_, FALSE);
        runner_.Cancel();
    }
}

LRESULT MergeWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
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
            PaintHeaderBanner(hdc, rc, theme_, kMergeAccent, VectorIconKind::Merge,
                              L"Video Birleştirme Modülü",
                              L"Birden fazla videoyu kayıpsız hızla veya tam uyumlulukla tek videoda birleştirin");
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, TRANSPARENT);
            if (ctrl == lblCompat_) {
                if (clips_.size() < 2) SetTextColor(hdc, theme_.colMuted);
                else SetTextColor(hdc, lastCompat_.fastCopySafe ? theme_.colSuccess : theme_.colWarning);
            } else if (ctrl == lblStatus_) {
                SetTextColor(hdc, kMergeAccent);
            } else {
                SetTextColor(hdc, theme_.colText);
            }
            return reinterpret_cast<LRESULT>(theme_.brBg);
        }

        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (dis && dis->CtlID == IDC_BTN_START) {
                DrawAccentButton(dis, theme_, kMergeAccent, kMergeAccentPress);
                return TRUE;
            }
            break;
        }

        case WM_DROPFILES: {
            auto files = ExtractDroppedFiles(reinterpret_cast<HDROP>(wParam));
            if (!runner_.IsRunning() && !files.empty()) {
                AddFilesAsync(files);
            }
            return 0;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (code == BN_CLICKED) {
                switch (id) {
                    case IDC_BTN_ADD: {
                        auto files = OpenMultipleMediaDialog(hwnd_, L"Birleştirilecek Videoları Seçin");
                        if (!files.empty()) AddFilesAsync(files);
                        return 0;
                    }
                    case IDC_BTN_UP:     MoveSelected(-1); return 0;
                    case IDC_BTN_DOWN:   MoveSelected(+1); return 0;
                    case IDC_BTN_REMOVE: RemoveSelected(); return 0;
                    case IDC_BTN_CLEAR:
                        clips_.clear();
                        SetControlText(edOutput_, L"");
                        RefreshListView();
                        return 0;
                    case IDC_RAD_FAST:
                    case IDC_RAD_COMPAT:
                        UpdateModeUi();
                        return 0;
                    case IDC_BTN_BROWSE_OUT: {
                        static const wchar_t kSaveFilter[] =
                            L"MP4 Video (*.mp4)\0*.mp4\0MKV Video (*.mkv)\0*.mkv\0MOV Video (*.mov)\0*.mov\0Tüm Dosyalar (*.*)\0*.*\0\0";
                        auto p = SaveMediaDialog(hwnd_, L"Birleştirilen Videoyu Kaydet", GetControlText(edOutput_), kSaveFilter, L"mp4");
                        if (!p.empty()) SetControlText(edOutput_, p);
                        return 0;
                    }
                    case IDC_BTN_START:    OnStartMerge(); return 0;
                    case IDC_BTN_CANCEL:   OnCancel(); return 0;
                    case IDC_BTN_OPEN_OUT: OpenPathInExplorer(lastOutputPath_); return 0;
                }
            }
            break;
        }

        case WM_VX_PROBE_DONE: {
            std::unique_ptr<MergeProbeBatch> batch(reinterpret_cast<MergeProbeBatch*>(lParam));
            if (batch) {
                int addedCount = 0;
                for (auto& m : batch->probed) {
                    if (m.valid) {
                        clips_.push_back(std::move(m));
                        ++addedCount;
                    } else {
                        AppendLogLine(edLog_, L"Uyarı (" + std::filesystem::path(m.filePath).filename().wstring() + L"): " + m.error);
                    }
                }
                RefreshListView(static_cast<int>(clips_.size()) - 1);
                SetControlText(lblStatus_, L"Hazır (" + std::to_wstring(clips_.size()) + L" video)");
                if (addedCount > 0) {
                    AppendLogLine(edLog_, std::to_wstring(addedCount) + L" video listeye eklendi.");
                }
            }
            return 0;
        }

        case WM_VX_PROGRESS: {
            std::unique_ptr<ProgressPayload> p(reinterpret_cast<ProgressPayload*>(lParam));
            if (p) {
                SendMessageW(progress_, PBM_SETPOS, static_cast<WPARAM>(wParam), 0);
                wchar_t st[128];
                if (!p->speed.empty()) {
                    std::swprintf(st, 128, L"Birleştiriliyor... %%%.1f  (%ls)", p->percent, p->speed.c_str());
                } else {
                    std::swprintf(st, 128, L"Birleştiriliyor... %%%.1f", p->percent);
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
                                L"Birleştirme Başarılı", MB_OK | MB_ICONINFORMATION);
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
                                      L"Video birleştirme işlemi devam ediyor.\nİptal edip pencereyi kapatmak istiyor musunuz?",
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
                PostMessageW(mainOwner_, WM_VX_CHILD_CLOSED, static_cast<WPARAM>(ModuleId::Merge), 0);
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace videox
