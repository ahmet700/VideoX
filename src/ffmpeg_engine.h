#pragma once

#include "common.h"

#include <functional>
#include <thread>

namespace videox {

struct FFmpegEnv {
    std::wstring includeDir;
    std::wstring ffmpegPath;
    std::wstring ffprobePath;
    std::wstring versionLine;
    bool ffmpegFound = false;
    bool ffprobeFound = false;
    bool runningFromInclude = false;

    // Directly loaded & verified FFmpeg DLLs from include\ (avutil, avcodec, avformat, avfilter, etc.)
    bool dllsLoadedFromInclude = false;
    int loadedDllCount = 0;
    std::wstring avutilVersion;
    std::wstring avcodecVersion;
    std::wstring avformatVersion;
    std::wstring avfilterVersion;
    std::vector<std::wstring> loadedDllNames;

    bool hasNvencH264 = false;
    bool hasNvencHevc = false;
};

struct MediaInfo {
    bool valid = false;
    std::wstring filePath;
    std::wstring error;

    double durationSec = 0.0;
    uint64_t fileSizeBytes = 0;
    std::wstring formatName;

    bool hasVideo = false;
    std::wstring videoCodec;
    int width = 0;
    int height = 0;
    double fps = 0.0;

    bool hasAudio = false;
    std::wstring audioCodec;
    int audioChannels = 0;
    int sampleRate = 0;

    std::wstring SummaryText() const;
    std::wstring ResolutionText() const;
};

enum class SplitMode {
    Range = 0,          // Start -> End
    EqualDuration = 1,  // Every N seconds
    EqualParts = 2      // Split into N equal parts
};

struct SplitOptions {
    std::wstring inputPath;
    std::wstring outputPath;     // Full file path for Range mode, or directory for EqualDuration / EqualParts
    SplitMode mode = SplitMode::Range;
    double startSec = 0.0;
    double endSec = 0.0;
    double segmentSec = 60.0;
    int numParts = 2;
    bool fastCopy = true;        // true: -c copy (instant), false: frame-accurate re-encode
    bool useGpu = true;          // Use NVENC when re-encoding if available
};

enum class MergeMode {
    FastCopy = 0,       // Concat demuxer (-c copy)
    CompatibleReencode  // Filter complex normalizing video/audio (handles any combination)
};

enum class MergeTargetRes {
    AutoFirstVideo = 0,
    Res1080p = 1,
    Res720p = 2,
    Res480p = 3
};

struct MergeOptions {
    std::vector<std::wstring> inputPaths;
    std::wstring outputPath;
    MergeMode mode = MergeMode::FastCopy;
    MergeTargetRes targetRes = MergeTargetRes::AutoFirstVideo;
    bool useGpu = true;
    int crf = 21;
};

struct MergeCompatibility {
    bool fastCopySafe = true;
    std::wstring summary;
};

enum class ConvertFormat {
    MP4 = 0,
    MKV = 1,
    MOV = 2,
    AVI = 3,
    WEBM = 4,
    GIF = 5,
    MP3 = 6,
    WAV = 7,
    M4A = 8
};

enum class VideoCodecChoice {
    Auto = 0,
    CopyStream = 1,
    H264Cpu = 2,
    H264Nvenc = 3,
    H265Cpu = 4,
    H265Nvenc = 5,
    VP9 = 6
};

enum class QualityPreset {
    VeryHigh = 0, // CRF 18
    High = 1,     // CRF 21
    Medium = 2,   // CRF 25
    Compact = 3   // CRF 29
};

enum class ResolutionChoice {
    Original = 0,
    UHD_4K = 1,   // 3840x2160
    FHD_1080 = 2, // 1920x1080
    HD_720 = 3,   // 1280x720
    SD_480 = 4,   // 854x480
    Small_360 = 5 // 640x360
};

enum class AudioChoice {
    Aac192 = 0,
    Aac128 = 1,
    Copy = 2,
    Mute = 3
};

struct ConvertOptions {
    std::wstring inputPath;
    std::wstring outputPath;
    ConvertFormat format = ConvertFormat::MP4;
    VideoCodecChoice videoCodec = VideoCodecChoice::Auto;
    QualityPreset quality = QualityPreset::High;
    ResolutionChoice resolution = ResolutionChoice::Original;
    int targetFps = 0; // 0 = keep original
    AudioChoice audio = AudioChoice::Aac192;
};

enum class EnhancePreset {
    Custom = 0,
    GeneralBoost = 1,
    UpscaleSharpen1080 = 2,
    LowLightDenoise = 3,
    OldCameraRestore = 4,
    VividCinematic = 5
};

enum class EnhanceUpscale {
    KeepOriginal = 0,
    Upscale1080p = 1,
    Upscale1440p = 2,
    Upscale4K = 3,
    Scale2x = 4
};

enum class EnhanceDenoise {
    None = 0,
    Light3D = 1,     // hqdn3d light (very fast)
    Medium3D = 2,    // hqdn3d medium (fast)
    StrongTemporal = 3, // atadenoise (great for night/camera grain)
    DeepNlmeans = 4  // nlmeans (highest quality, slower)
};

enum class EnhanceSharpen {
    None = 0,
    Light = 1,   // cas=0.25
    Medium = 2,  // cas=0.45
    Strong = 3   // cas=0.70
};

enum class EnhanceColor {
    Original = 0,
    NaturalBoost = 1, // subtle contrast + saturation
    Vivid = 2,        // punchy colors & contrast
    BrightenDark = 3, // lift shadows & brightness for dark footage
    Cinematic = 4     // rich contrast & gentle warmth
};

enum class EnhanceAudio {
    CopyOriginal = 0,
    Loudnorm = 1,
    DenoiseAndLoudnorm = 2
};

struct EnhanceOptions {
    std::wstring inputPath;
    std::wstring outputPath;

    EnhanceUpscale upscale = EnhanceUpscale::KeepOriginal;
    EnhanceDenoise denoise = EnhanceDenoise::Light3D;
    EnhanceSharpen sharpen = EnhanceSharpen::Medium;
    EnhanceColor color = EnhanceColor::NaturalBoost;
    EnhanceAudio audio = EnhanceAudio::Loudnorm;

    bool deband = true;
    bool deshake = false;
    bool deinterlace = false;

    bool useHevc = false;       // false = H.264, true = H.265/HEVC
    bool useGpu = true;         // NVENC when available
    QualityPreset quality = QualityPreset::VeryHigh;

    bool previewMode = false;   // If true, processes only a 5-second sample
    double previewStartSec = 0.0;
    double previewDurationSec = 5.0;
};

struct BuiltCommand {
    bool ok = false;
    std::wstring error;
    std::vector<std::wstring> args;   // Arguments passed to ffmpeg.exe (excluding exe path)
    double expectedDurationSec = 0.0;
    std::wstring tempFileToCleanup;
    std::wstring primaryOutputPath;   // Output file or folder
    std::wstring description;
};

struct RunResult {
    bool success = false;
    bool cancelled = false;
    int exitCode = -1;
    double elapsedSec = 0.0;
    std::wstring errorOutput;
};

using ProgressCallback = std::function<void(const ProgressPayload&)>;
using LogCallback = std::function<void(const std::wstring&)>;

// Global environment discovery & runtime storage (settings stored in include\videox_settings.ini)
FFmpegEnv DetectFFmpegEnvironment(const std::wstring& customFfmpegPath = L"");
FFmpegEnv GetCurrentFFmpegEnv();
void SetCurrentFFmpegEnv(const FFmpegEnv& env);
std::wstring LoadSavedCustomFFmpegPath();
void SaveCustomFFmpegPath(const std::wstring& path);

// Proper Windows command-line argument quoting
std::wstring QuoteWindowsArg(const std::wstring& arg);
std::wstring BuildCommandLine(const std::wstring& exePath, const std::vector<std::wstring>& args);

// Probe media using ffprobe
MediaInfo ProbeMedia(const std::wstring& filePath, const FFmpegEnv& env);

// Compatibility checker for Merge module
MergeCompatibility CheckMergeCompatibility(const std::vector<MediaInfo>& clips);

// Command builders for each module
BuiltCommand BuildSplitCommand(const SplitOptions& opts, const MediaInfo& info, const FFmpegEnv& env);
BuiltCommand BuildMergeCommand(const MergeOptions& opts, const std::vector<MediaInfo>& infos, const FFmpegEnv& env);
BuiltCommand BuildConvertCommand(const ConvertOptions& opts, const MediaInfo& info, const FFmpegEnv& env);
BuiltCommand BuildEnhanceCommand(const EnhanceOptions& opts, const MediaInfo& info, const FFmpegEnv& env);

// Format helpers
std::wstring FormatExtension(ConvertFormat fmt);
bool IsAudioOnlyFormat(ConvertFormat fmt);

// Process runner supporting clean cancellation (Windows Job Object) & real-time progress
class FFmpegRunner {
public:
    FFmpegRunner() = default;
    ~FFmpegRunner();

    FFmpegRunner(const FFmpegRunner&) = delete;
    FFmpegRunner& operator=(const FFmpegRunner&) = delete;

    // Synchronous execution (call from worker thread)
    RunResult Execute(const std::wstring& ffmpegPath,
                      const BuiltCommand& cmd,
                      ProgressCallback onProgress,
                      LogCallback onLog);

    // Thread-safe cancel from UI thread
    void Cancel();
    bool IsRunning() const { return running_.load(); }

private:
    std::atomic<bool> running_{false};
    std::atomic<bool> cancelled_{false};
    std::mutex handleMutex_;
    HANDLE hJob_ = nullptr;
    HANDLE hProcess_ = nullptr;
};

} // namespace videox
