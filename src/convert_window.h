#pragma once

#include "ffmpeg_engine.h"
#include "ui_helpers.h"

#include <thread>

namespace videox {

class ConvertWindow {
public:
    explicit ConvertWindow(HWND mainOwner);
    ~ConvertWindow();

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
    void UpdateOptionsUi();
    void UpdateSuggestedOutput(bool forceUpdateExtOnly = false);
    void SetRunningState(bool running);
    void StartProbe(const std::wstring& path);
    void OnStartConvert();
    void OnCancel();

    ConvertFormat SelectedFormat() const;
    VideoCodecChoice SelectedCodec() const;
    int SelectedFps() const;

    HWND mainOwner_ = nullptr;
    HWND hwnd_ = nullptr;
    UiTheme theme_;

    HWND edInput_ = nullptr;
    HWND btnBrowseIn_ = nullptr;
    HWND lblInfo_ = nullptr;

    HWND cmbFormat_ = nullptr;
    HWND cmbCodec_ = nullptr;
    HWND cmbQuality_ = nullptr;
    HWND cmbRes_ = nullptr;
    HWND cmbFps_ = nullptr;
    HWND cmbAudio_ = nullptr;
    HWND lblHint_ = nullptr;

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
