#pragma once

#include "ffmpeg_engine.h"
#include "ui_helpers.h"

#include <thread>

namespace videox {

class MergeWindow {
public:
    explicit MergeWindow(HWND mainOwner);
    ~MergeWindow();

    bool Show();
    void Focus();
    bool IsOpen() const { return hwnd_ != nullptr && IsWindow(hwnd_); }
    bool IsBusy() const { return runner_.IsRunning() || probing_.load(); }
    void ForceCancelAndClose();
    HWND Handle() const { return hwnd_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void AddFilesAsync(const std::vector<std::wstring>& paths);
    void RefreshListView(int selectIndex = -1);
    void UpdateCompatibilityBanner();
    void UpdateModeUi();
    void UpdateSuggestedOutput();
    void MoveSelected(int delta);
    void RemoveSelected();
    void SetRunningState(bool running);
    void OnStartMerge();
    void OnCancel();

    HWND mainOwner_ = nullptr;
    HWND hwnd_ = nullptr;
    UiTheme theme_;

    HWND lvFiles_ = nullptr;
    HWND btnAdd_ = nullptr;
    HWND btnUp_ = nullptr;
    HWND btnDown_ = nullptr;
    HWND btnRemove_ = nullptr;
    HWND btnClear_ = nullptr;
    HWND lblCompat_ = nullptr;

    HWND radFast_ = nullptr;
    HWND radCompat_ = nullptr;
    HWND cmbRes_ = nullptr;
    HWND chkGpu_ = nullptr;

    HWND edOutput_ = nullptr;
    HWND btnBrowseOut_ = nullptr;

    HWND btnStart_ = nullptr;
    HWND btnCancel_ = nullptr;
    HWND btnOpenOut_ = nullptr;
    HWND lblStatus_ = nullptr;
    HWND progress_ = nullptr;
    HWND edLog_ = nullptr;

    std::vector<MediaInfo> clips_;
    MergeCompatibility lastCompat_;
    std::wstring lastOutputPath_;

    FFmpegRunner runner_;
    std::thread workerThread_;
    std::thread probeThread_;
    std::atomic<bool> probing_{false};
};

} // namespace videox
