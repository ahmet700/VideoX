#pragma once

#include "convert_window.h"
#include "enhance_window.h"
#include "ffmpeg_engine.h"
#include "merge_window.h"
#include "split_window.h"
#include "ui_helpers.h"

#include <memory>
#include <thread>

namespace videox {

class MainWindow {
public:
    MainWindow() = default;
    ~MainWindow();

    bool CreateAndShow(int nCmdShow);
    HWND Handle() const { return hwnd_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void StartEnvProbeAsync(const std::wstring& customFfmpegPath = L"");
    void UpdateEnvLabel();
    void RedrawCards();

    HWND hwnd_ = nullptr;
    UiTheme theme_;

    HWND lblEnv_ = nullptr;
    HWND btnIncludeDir_ = nullptr;
    HWND btnFfmpegPath_ = nullptr;
    HWND btnSplitCard_ = nullptr;
    HWND btnMergeCard_ = nullptr;
    HWND btnConvertCard_ = nullptr;
    HWND btnEnhanceCard_ = nullptr;
    HWND lblFooter_ = nullptr;

    std::unique_ptr<SplitWindow> splitWin_;
    std::unique_ptr<MergeWindow> mergeWin_;
    std::unique_ptr<ConvertWindow> convertWin_;
    std::unique_ptr<EnhanceWindow> enhanceWin_;

    std::thread envThread_;
    bool envReady_ = false;
};

} // namespace videox
