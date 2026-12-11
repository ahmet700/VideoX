#include "../src/ffmpeg_engine.h"

#include <cassert>
#include <filesystem>
#include <iostream>

using namespace videox;
namespace fs = std::filesystem;

static int g_passed = 0;
static int g_failed = 0;

static void Check(bool cond, const std::string& label) {
    if (cond) {
        ++g_passed;
        std::cout << "[PASS] " << label << "\n";
    } else {
        ++g_failed;
        std::cerr << "[FAIL] " << label << "\n";
    }
}

int wmain() {
    std::cout << "=== VideoX Studio Engine End-to-End Test ===\n";

    FFmpegEnv env = DetectFFmpegEnvironment();
    Check(env.ffmpegFound, "FFmpeg detected: " + WideToUtf8(env.ffmpegPath));
    Check(env.ffprobeFound, "FFprobe detected: " + WideToUtf8(env.ffprobePath));
    Check(env.runningFromInclude, "FFmpeg running directly from include\\ directory");
    Check(env.dllsLoadedFromInclude && env.loadedDllCount >= 7,
          "FFmpeg shared DLLs loaded & verified from include\\ (" + std::to_string(env.loadedDllCount) + " DLLs: avcodec " +
          WideToUtf8(env.avcodecVersion) + ", avformat " + WideToUtf8(env.avformatVersion) + ", avfilter " +
          WideToUtf8(env.avfilterVersion) + ")");
    std::cout << "  NVENC H.264: " << (env.hasNvencH264 ? "YES" : "NO")
              << " | NVENC HEVC: " << (env.hasNvencHevc ? "YES" : "NO") << "\n";

    if (!env.ffmpegFound || !env.ffprobeFound) return 1;

    // 1. Unit tests for timestamp parsing & formatting
    double sec = 0;
    Check(ParseTimestamp(L"00:01:30.500", sec) && std::abs(sec - 90.5) < 1e-4, "ParseTimestamp HH:MM:SS.mmm");
    Check(ParseTimestamp(L"02:15", sec) && std::abs(sec - 135.0) < 1e-4, "ParseTimestamp MM:SS");
    Check(ParseTimestamp(L"45.25", sec) && std::abs(sec - 45.25) < 1e-4, "ParseTimestamp seconds");
    Check(!ParseTimestamp(L"abc", sec), "ParseTimestamp rejects invalid");
    Check(FormatDuration(3661.5, true) == L"01:01:01.500", "FormatDuration HH:MM:SS.mmm");

    // 2. Create temp workspace with Turkish Unicode + spaces + single quote in filenames!
    fs::path tmp = fs::temp_directory_path() / L"videox_test_Türkçe_alan";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    FFmpegRunner runner;

    // Generate 6-second 640x360 H.264+AAC clip A (with Turkish name & spaces)
    fs::path clipA = tmp / L"Örnek Video 1 (ğüşiöç).mp4";
    {
        BuiltCommand gen;
        gen.ok = true;
        gen.expectedDurationSec = 6.0;
        gen.args = {
            L"-y", L"-hide_banner", L"-nostdin", L"-v", L"error", L"-progress", L"pipe:1", L"-nostats",
            L"-f", L"lavfi", L"-i", L"testsrc2=size=640x360:rate=30:duration=6",
            L"-f", L"lavfi", L"-i", L"sine=frequency=440:sample_rate=48000:duration=6",
            L"-c:v", L"libx264", L"-preset", L"ultrafast", L"-pix_fmt", L"yuv420p", L"-g", L"30",
            L"-c:a", L"aac", L"-b:a", L"128k",
            clipA.wstring()
        };
        auto r = runner.Execute(env.ffmpegPath, gen, nullptr, nullptr);
        Check(r.success && fs::exists(clipA), "Generate test clip A (Turkish Unicode path)");
    }

    // Generate 3-second 640x360 same-codec clip B (with single quote in name for concat escaping test!)
    fs::path clipB = tmp / L"Ahmet'in Videosu 2.mp4";
    {
        BuiltCommand gen;
        gen.ok = true;
        gen.expectedDurationSec = 3.0;
        gen.args = {
            L"-y", L"-hide_banner", L"-nostdin", L"-v", L"error", L"-progress", L"pipe:1", L"-nostats",
            L"-f", L"lavfi", L"-i", L"testsrc2=size=640x360:rate=30:duration=3",
            L"-f", L"lavfi", L"-i", L"sine=frequency=660:sample_rate=48000:duration=3",
            L"-c:v", L"libx264", L"-preset", L"ultrafast", L"-pix_fmt", L"yuv420p", L"-g", L"30",
            L"-c:a", L"aac", L"-b:a", L"128k",
            clipB.wstring()
        };
        auto r = runner.Execute(env.ffmpegPath, gen, nullptr, nullptr);
        Check(r.success && fs::exists(clipB), "Generate test clip B (single quote in filename)");
    }

    // Generate 2-second 480x270 SILENT clip C (heterogeneous resolution & NO audio!)
    fs::path clipC = tmp / L"Sessiz_Klip_480x270.mkv";
    {
        BuiltCommand gen;
        gen.ok = true;
        gen.expectedDurationSec = 2.0;
        gen.args = {
            L"-y", L"-hide_banner", L"-nostdin", L"-v", L"error", L"-progress", L"pipe:1", L"-nostats",
            L"-f", L"lavfi", L"-i", L"testsrc=size=480x270:rate=25:duration=2",
            L"-c:v", L"libx264", L"-preset", L"ultrafast", L"-pix_fmt", L"yuv420p",
            clipC.wstring()
        };
        auto r = runner.Execute(env.ffmpegPath, gen, nullptr, nullptr);
        Check(r.success && fs::exists(clipC), "Generate silent heterogeneous clip C (480x270 MKV, no audio)");
    }

    // 3. Test FFprobe
    MediaInfo infoA = ProbeMedia(clipA.wstring(), env);
    MediaInfo infoB = ProbeMedia(clipB.wstring(), env);
    MediaInfo infoC = ProbeMedia(clipC.wstring(), env);
    Check(infoA.valid && infoA.width == 640 && infoA.height == 360 && infoA.hasAudio && std::abs(infoA.durationSec - 6.0) < 0.3,
          "FFprobe clip A metadata accurate");
    Check(infoC.valid && infoC.width == 480 && infoC.height == 270 && !infoC.hasAudio,
          "FFprobe clip C silent video detected");

    // 4. Test Split — Mode 1: Range Cut (Fast Copy)
    {
        SplitOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = (tmp / L"split_range_fast.mp4").wstring();
        opts.mode = SplitMode::Range;
        opts.startSec = 1.0;
        opts.endSec = 4.0;
        opts.fastCopy = true;
        auto cmd = BuildSplitCommand(opts, infoA, env);
        int progressCallbacks = 0;
        auto r = runner.Execute(env.ffmpegPath, cmd, [&](const ProgressPayload&) { ++progressCallbacks; }, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && outInfo.durationSec >= 2.0 && outInfo.durationSec <= 4.2 && progressCallbacks > 0,
              "Split Range (Fast -c copy) + progress callback");
    }

    // 5. Test Split — Mode 1: Range Cut (Frame-Accurate Re-encode with GPU if available)
    {
        SplitOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = (tmp / L"split_range_accurate.mp4").wstring();
        opts.mode = SplitMode::Range;
        opts.startSec = 1.5;
        opts.endSec = 4.0;
        opts.fastCopy = false;
        opts.useGpu = true;
        auto cmd = BuildSplitCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && std::abs(outInfo.durationSec - 2.5) < 0.3,
              "Split Range (Frame-Accurate Re-encode, 2.5s exact)");
    }

    // 6. Test Split — Mode 2: Equal Duration (2s segments of 6s video -> 3 parts)
    {
        fs::path outDir = tmp / L"parts_dur";
        SplitOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = outDir.wstring();
        opts.mode = SplitMode::EqualDuration;
        opts.segmentSec = 2.0;
        opts.fastCopy = true;
        auto cmd = BuildSplitCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        int count = 0;
        for (auto& e : fs::directory_iterator(outDir)) {
            if (e.is_regular_file()) ++count;
        }
        Check(cmd.ok && r.success && count == 3, "Split Equal Duration (2s x 3 parts = " + std::to_string(count) + ")");
    }

    // 7. Test Split — Mode 3: Equal N Parts (N=3, Accurate NVENC)
    {
        fs::path outDir = tmp / L"parts_n3";
        SplitOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = outDir.wstring();
        opts.mode = SplitMode::EqualParts;
        opts.numParts = 3;
        opts.fastCopy = false;
        opts.useGpu = true;
        auto cmd = BuildSplitCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        int count = 0;
        for (auto& e : fs::directory_iterator(outDir)) {
            if (e.is_regular_file()) ++count;
        }
        Check(cmd.ok && r.success && count == 3, "Split Equal N Parts (strictly 3 parts = " + std::to_string(count) + ")");
    }

    // 7b. Test Split — Mode 2: Equal Duration (Accurate NVENC, 2s x 3 parts)
    {
        fs::path outDir = tmp / L"parts_dur_nvenc";
        SplitOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = outDir.wstring();
        opts.mode = SplitMode::EqualDuration;
        opts.segmentSec = 2.0;
        opts.fastCopy = false;
        opts.useGpu = true;
        auto cmd = BuildSplitCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        int count = 0;
        for (auto& e : fs::directory_iterator(outDir)) {
            if (e.is_regular_file()) ++count;
        }
        Check(cmd.ok && r.success && count == 3, "Split Equal Duration Accurate NVENC (2s x 3 parts = " + std::to_string(count) + ")");
    }

    // 8. Test Merge Compatibility Checker
    {
        auto compatSame = CheckMergeCompatibility({infoA, infoB});
        auto compatDiff = CheckMergeCompatibility({infoA, infoC});
        Check(compatSame.fastCopySafe, "Merge compatibility: same format detected as FastCopy-safe");
        Check(!compatDiff.fastCopySafe, "Merge compatibility: heterogeneous format flagged properly");
    }

    // 9. Test Merge — Fast Copy (including Turkish path + apostrophe path!)
    {
        MergeOptions opts;
        opts.inputPaths = {clipA.wstring(), clipB.wstring()};
        opts.outputPath = (tmp / L"merged_fast.mp4").wstring();
        opts.mode = MergeMode::FastCopy;
        auto cmd = BuildMergeCommand(opts, {infoA, infoB}, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && std::abs(outInfo.durationSec - 9.0) < 0.4,
              "Merge Fast (-c copy) with Unicode & apostrophe paths (~9s)");
        Check(!fs::exists(cmd.tempFileToCleanup), "Merge temp concat list file cleaned up automatically");
    }

    // 10. Test Merge — Compatible Re-encode (640x360 audio + 480x270 SILENT MKV -> 1280x720 MP4!)
    {
        MergeOptions opts;
        opts.inputPaths = {clipA.wstring(), clipC.wstring(), clipB.wstring()};
        opts.outputPath = (tmp / L"merged_compat.mp4").wstring();
        opts.mode = MergeMode::CompatibleReencode;
        opts.targetRes = MergeTargetRes::Res720p;
        opts.useGpu = true;
        auto cmd = BuildMergeCommand(opts, {infoA, infoC, infoB}, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && outInfo.width == 1280 && outInfo.height == 720 &&
              outInfo.hasAudio && std::abs(outInfo.durationSec - 11.0) < 0.6,
              "Merge Compatible (heterogeneous + silent MKV -> 1280x720 MP4 with audio, ~11s)");
    }

    // 11. Test Convert — Lossless Remux MP4 -> MKV
    {
        ConvertOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = (tmp / L"converted_remux.mkv").wstring();
        opts.format = ConvertFormat::MKV;
        opts.videoCodec = VideoCodecChoice::CopyStream;
        opts.audio = AudioChoice::Copy;
        auto cmd = BuildConvertCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && std::abs(outInfo.durationSec - 6.0) < 0.3,
              "Convert Remux (MP4 -> MKV -c copy)");
    }

    // 12. Test Convert — H.265/HEVC (NVENC if available) + Downscale 480p
    {
        ConvertOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = (tmp / L"converted_hevc.mp4").wstring();
        opts.format = ConvertFormat::MP4;
        opts.videoCodec = env.hasNvencHevc ? VideoCodecChoice::H265Nvenc : VideoCodecChoice::H265Cpu;
        opts.resolution = ResolutionChoice::Small_360;
        opts.quality = QualityPreset::High;
        opts.audio = AudioChoice::Aac128;
        auto cmd = BuildConvertCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && outInfo.videoCodec == L"hevc",
              "Convert HEVC (" + std::string(env.hasNvencHevc ? "NVENC GPU" : "CPU") + ")");
    }

    // 13. Test Convert — High-Quality Palette GIF
    {
        ConvertOptions opts;
        opts.inputPath = clipB.wstring();
        opts.outputPath = (tmp / L"converted.gif").wstring();
        opts.format = ConvertFormat::GIF;
        opts.resolution = ResolutionChoice::Small_360;
        opts.targetFps = 15;
        auto cmd = BuildConvertCommand(opts, infoB, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        Check(cmd.ok && r.success && fs::exists(opts.outputPath) && fs::file_size(opts.outputPath) > 5000,
              "Convert Animated Palette GIF");
    }

    // 14. Test Convert — Audio Extract MP3
    {
        ConvertOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = (tmp / L"extracted.mp3").wstring();
        opts.format = ConvertFormat::MP3;
        auto cmd = BuildConvertCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && outInfo.hasAudio && !outInfo.hasVideo,
              "Convert Audio Extract (MP3)");
    }

    // 15. Test Input==Output Overwrite Guard
    {
        ConvertOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = clipA.wstring();
        auto cmd = BuildConvertCommand(opts, infoA, env);
        Check(!cmd.ok, "Guard blocks input == output overwrite");
    }

    // 16. Test Enhance — General Boost + 1080p Lanczos Upscale + CAS + Deband + Loudnorm + NVENC
    {
        EnhanceOptions opts;
        opts.inputPath = clipB.wstring(); // 640x360 -> 1920x1080
        opts.outputPath = (tmp / L"enhanced_1080p.mp4").wstring();
        opts.upscale = EnhanceUpscale::Upscale1080p;
        opts.denoise = EnhanceDenoise::Light3D;
        opts.sharpen = EnhanceSharpen::Medium;
        opts.color = EnhanceColor::NaturalBoost;
        opts.audio = EnhanceAudio::Loudnorm;
        opts.deband = true;
        opts.useGpu = true;
        auto cmd = BuildEnhanceCommand(opts, infoB, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && outInfo.width == 1920 && outInfo.height == 1080 && outInfo.hasAudio,
              "Enhance 1080p Lanczos Upscale + CAS + hqdn3d + Deband + Loudnorm");
    }

    // 17. Test Enhance — Night/Low-light (atadenoise + BrightenDark + Deinterlace + Deshake + Audio Denoise)
    {
        EnhanceOptions opts;
        opts.inputPath = clipB.wstring();
        opts.outputPath = (tmp / L"enhanced_restore.mp4").wstring();
        opts.upscale = EnhanceUpscale::KeepOriginal;
        opts.denoise = EnhanceDenoise::StrongTemporal;
        opts.sharpen = EnhanceSharpen::Light;
        opts.color = EnhanceColor::BrightenDark;
        opts.audio = EnhanceAudio::DenoiseAndLoudnorm;
        opts.deband = true;
        opts.deshake = true;
        opts.deinterlace = true;
        opts.useHevc = true;
        opts.useGpu = true;
        auto cmd = BuildEnhanceCommand(opts, infoB, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && outInfo.videoCodec == L"hevc",
              "Enhance Low-Light Restoration (bwdif + deshake + atadenoise + afftdn + HEVC)");
    }

    // 18. Test Enhance — 5-second Preview Mode (2s slice from 6s clip)
    {
        EnhanceOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = (tmp / L"enhanced_preview.mp4").wstring();
        opts.upscale = EnhanceUpscale::Scale2x;
        opts.sharpen = EnhanceSharpen::Strong;
        opts.color = EnhanceColor::Cinematic;
        opts.previewMode = true;
        opts.previewStartSec = 1.0;
        opts.previewDurationSec = 2.0;
        auto cmd = BuildEnhanceCommand(opts, infoA, env);
        auto r = runner.Execute(env.ffmpegPath, cmd, nullptr, nullptr);
        MediaInfo outInfo = ProbeMedia(opts.outputPath, env);
        Check(cmd.ok && r.success && outInfo.valid && outInfo.width == 1280 && outInfo.height == 720 &&
              std::abs(outInfo.durationSec - 2.0) < 0.4,
              "Enhance 2x Scale + Cinematic + Preview Mode (1280x720, ~2s)");
    }

    // 19. Test Enhance — Guard rejects no-op (no enhancement selected)
    {
        EnhanceOptions opts;
        opts.inputPath = clipA.wstring();
        opts.outputPath = (tmp / L"enhanced_noop.mp4").wstring();
        opts.upscale = EnhanceUpscale::KeepOriginal;
        opts.denoise = EnhanceDenoise::None;
        opts.sharpen = EnhanceSharpen::None;
        opts.color = EnhanceColor::Original;
        opts.audio = EnhanceAudio::CopyOriginal;
        opts.deband = false;
        opts.deshake = false;
        opts.deinterlace = false;
        auto cmd = BuildEnhanceCommand(opts, infoA, env);
        Check(!cmd.ok, "Enhance guard rejects no-op enhancement");
    }

    fs::remove_all(tmp, ec);

    std::cout << "===========================================\n";
    std::cout << "PASSED: " << g_passed << " | FAILED: " << g_failed << "\n";
    return g_failed == 0 ? 0 : 1;
}
