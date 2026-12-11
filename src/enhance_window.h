#pragma once

#include "ffmpeg_engine.h"
#include "ui_helpers.h"

#include <thread>

namespace videox {

class EnhanceWindow {
public:
    explicit EnhanceWindow(HWND mainOwner);
    ~EnhanceWindow();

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
    void ApplyPreset(int presetIndex);
    void MarkCustomPreset();
    void UpdateSuggestedOutput();
    void SetRunningState(bool running);
    void StartProbe(const std::wstring& path);
    void OnStartEnhance(bool previewMode);
    void OnCancel();

    HWND mainOwner_ = nullptr;
    HWND hwnd_ = nullptr;
    UiTheme theme_;

    HWND edInput_ = nullptr;
    HWND btnBrowseIn_ = nullptr;
    HWND lblInfo_ = nullptr;

    HWND cmbPreset_ = nullptr;
    HWND cmbUpscale_ = nullptr;
    HWND cmbSharpen_ = nullptr;
    HWND cmbDenoise_ = nullptr;
    HWND cmbColor_ = nullptr;
    HWND cmbAudio_ = nullptr;
    HWND cmbQuality_ = nullptr;

    HWND chkDeband_ = nullptr;
    HWND chkDeshake_ = nullptr;
    HWND chkDeinterlace_ = nullptr;
    HWND chkGpu_ = nullptr;
    HWND chkHevc_ = nullptr;

    HWND edOutput_ = nullptr;
    HWND btnBrowseOut_ = nullptr;

    HWND btnStart_ = nullptr;
    HWND btnPreview_ = nullptr;
    HWND btnCancel_ = nullptr;
    HWND btnOpenOut_ = nullptr;
    HWND lblStatus_ = nullptr;
    HWND progress_ = nullptr;
    HWND edLog_ = nullptr;

    bool applyingPreset_ = false;
    MediaInfo currentMedia_;
    std::wstring lastOutputPath_;
    FFmpegRunner runner_;
    std::thread workerThread_;
    std::thread probeThread_;
    std::atomic<bool> probing_{false};
    std::atomic<uint64_t> probeSeq_{0};
};

} // namespace videox
