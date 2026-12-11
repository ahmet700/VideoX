#pragma once

#include "ffmpeg_engine.h"
#include "ui_helpers.h"

#include <thread>

namespace videox {

class SplitWindow {
public:
    explicit SplitWindow(HWND mainOwner);
    ~SplitWindow();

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
    void UpdateModeUi();
    void UpdateSuggestedOutput();
    void UpdateRangePreview();
    void SetRunningState(bool running);
    void StartProbe(const std::wstring& path);
    void OnStartSplit();
    void OnCancel();

    HWND mainOwner_ = nullptr;
    HWND hwnd_ = nullptr;
    UiTheme theme_;

    // Controls
    HWND edInput_ = nullptr;
    HWND btnBrowseIn_ = nullptr;
    HWND lblInfo_ = nullptr;

    HWND radRange_ = nullptr;
    HWND radEqDur_ = nullptr;
    HWND radEqParts_ = nullptr;

    HWND edStart_ = nullptr;
    HWND edEnd_ = nullptr;
    HWND btnToEnd_ = nullptr;
    HWND lblPreview_ = nullptr;

    HWND edSegDur_ = nullptr;
    HWND edNumParts_ = nullptr;
    HWND lblSegHint_ = nullptr;

    HWND chkFast_ = nullptr;
    HWND chkGpu_ = nullptr;

    HWND edOutput_ = nullptr;
    HWND btnBrowseOut_ = nullptr;

    HWND btnStart_ = nullptr;
    HWND btnCancel_ = nullptr;
    HWND btnOpenOut_ = nullptr;
    HWND lblStatus_ = nullptr;
    HWND progress_ = nullptr;
    HWND edLog_ = nullptr;

    MediaInfo currentMedia_;
    std::wstring lastOutputPath_;
    FFmpegRunner runner_;
    std::thread workerThread_;
    std::thread probeThread_;
    std::atomic<bool> probing_{false};
    std::atomic<uint64_t> probeSeq_{0};
};

} // namespace videox
