#include "ffmpeg_engine.h"

#include <chrono>
#include <fstream>
#include <map>

namespace videox {

namespace {

std::mutex g_envMutex;
FFmpegEnv g_currentEnv;

bool FileExistsW(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

std::wstring FormatAvVersion(unsigned ver) {
    unsigned maj = (ver >> 16) & 0xFF;
    unsigned min = (ver >> 8) & 0xFF;
    unsigned mic = ver & 0xFF;
    return std::to_wstring(maj) + L"." + std::to_wstring(min) + L"." + std::to_wstring(mic);
}

std::wstring FindDllMatchingPrefix(const std::wstring& dir, const std::wstring& prefixLower) {
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::path(dir), ec)) return L"";
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(dir), ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::wstring fname = entry.path().filename().wstring();
        std::wstring lower = ToLowerWide(fname);
        if (lower.rfind(prefixLower, 0) == 0 && lower.size() > 4 &&
            lower.substr(lower.size() - 4) == L".dll") {
            return entry.path().wstring();
        }
    }
    return L"";
}

void LoadAndVerifyIncludeFFmpegDlls(FFmpegEnv& env) {
    env.includeDir = GetIncludeDirectory();
    env.dllsLoadedFromInclude = false;
    env.loadedDllCount = 0;
    env.loadedDllNames.clear();

    struct DllSpec {
        const wchar_t* prefix;
        const char* versionFn;
        std::wstring* outVersion;
    };
    DllSpec specs[] = {
        {L"avutil-",     "avutil_version",   &env.avutilVersion},
        {L"swresample-", "swresample_version", nullptr},
        {L"swscale-",    "swscale_version",  nullptr},
        {L"avcodec-",    "avcodec_version",  &env.avcodecVersion},
        {L"avformat-",   "avformat_version", &env.avformatVersion},
        {L"avfilter-",   "avfilter_version", &env.avfilterVersion},
        {L"avdevice-",   "avdevice_version", nullptr}
    };

    using AvVerFn = unsigned(__cdecl*)();
    std::vector<HMODULE> loadedMods;

    for (const auto& sp : specs) {
        std::wstring dllPath = FindDllMatchingPrefix(env.includeDir, sp.prefix);
        if (dllPath.empty()) continue;

        HMODULE hMod = LoadLibraryExW(dllPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!hMod) continue;

        loadedMods.push_back(hMod);
        env.loadedDllNames.push_back(std::filesystem::path(dllPath).filename().wstring());
        ++env.loadedDllCount;

        if (sp.versionFn && sp.outVersion) {
            if (auto fn = reinterpret_cast<AvVerFn>(reinterpret_cast<void*>(GetProcAddress(hMod, sp.versionFn)))) {
                *sp.outVersion = FormatAvVersion(fn());
            }
        }
    }

    // Core FFmpeg runtime verified if avutil + avcodec + avformat + avfilter loaded cleanly from include/
    env.dllsLoadedFromInclude = (!env.avutilVersion.empty() && !env.avcodecVersion.empty() &&
                                 !env.avformatVersion.empty() && !env.avfilterVersion.empty());

    // Release temporary probe handles in reverse dependency order so DLLs aren't locked if user updates include/
    for (auto it = loadedMods.rbegin(); it != loadedMods.rend(); ++it) {
        FreeLibrary(*it);
    }
}

std::wstring FindExecutableOnPath(const std::wstring& exeName) {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = SearchPathW(nullptr, exeName.c_str(), nullptr, static_cast<DWORD>(std::size(buf)), buf, nullptr);
    if (len > 0 && len < std::size(buf)) {
        return std::wstring(buf, len);
    }
    return L"";
}

// Lightweight synchronous process execution capturing stdout and stderr safely with dual threads
bool RunCaptureProcess(const std::wstring& exePath,
                       const std::vector<std::wstring>& args,
                       std::string& outStdout,
                       std::string& outStderr,
                       int& outExitCode,
                       DWORD timeoutMs = 15000) {
    outStdout.clear();
    outStderr.clear();
    outExitCode = -1;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hOutRead = nullptr, hOutWrite = nullptr;
    HANDLE hErrRead = nullptr, hErrWrite = nullptr;
    if (!CreatePipe(&hOutRead, &hOutWrite, &sa, 0)) return false;
    if (!CreatePipe(&hErrRead, &hErrWrite, &sa, 0)) {
        CloseHandle(hOutRead);
        CloseHandle(hOutWrite);
        return false;
    }

    SetHandleInformation(hOutRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hErrRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hNul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = (hNul != INVALID_HANDLE_VALUE) ? hNul : nullptr;
    si.hStdOutput = hOutWrite;
    si.hStdError = hErrWrite;

    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = BuildCommandLine(exePath, args);
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    std::wstring workDir = std::filesystem::path(exePath).parent_path().wstring();

    BOOL created = CreateProcessW(
        exePath.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si,
        &pi);

    CloseHandle(hOutWrite);
    CloseHandle(hErrWrite);
    if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);

    if (!created) {
        CloseHandle(hOutRead);
        CloseHandle(hErrRead);
        return false;
    }

    auto readAll = [](HANDLE h, std::string& dst) {
        char buf[4096];
        DWORD readBytes = 0;
        while (ReadFile(h, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0) {
            dst.append(buf, readBytes);
        }
    };

    std::thread tOut(readAll, hOutRead, std::ref(outStdout));
    std::thread tErr(readAll, hErrRead, std::ref(outStderr));

    DWORD waitRes = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (waitRes == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    outExitCode = static_cast<int>(exitCode);

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (tOut.joinable()) tOut.join();
    if (tErr.joinable()) tErr.join();

    CloseHandle(hOutRead);
    CloseHandle(hErrRead);
    return waitRes == WAIT_OBJECT_0;
}

bool TestEncoderWorks(const std::wstring& ffmpegPath, const std::wstring& encoderName) {
    std::string outS, errS;
    int code = -1;
    std::vector<std::wstring> args = {
        L"-hide_banner", L"-nostdin", L"-v", L"error",
        L"-f", L"lavfi", L"-i", L"color=c=black:s=256x256:d=0.05",
        L"-c:v", encoderName,
        L"-f", L"null", L"-"
    };
    return RunCaptureProcess(ffmpegPath, args, outS, errS, code, 8000) && code == 0;
}

double ParseFraction(const std::string& frac) {
    auto slash = frac.find('/');
    if (slash == std::string::npos) {
        try { return std::stod(frac); } catch (...) { return 0.0; }
    }
    try {
        double num = std::stod(frac.substr(0, slash));
        double den = std::stod(frac.substr(slash + 1));
        if (den > 0.0) return num / den;
    } catch (...) {}
    return 0.0;
}

int MakeEven(int v) {
    if (v <= 2) return 2;
    return (v / 2) * 2;
}

int QualityToCrf(QualityPreset q) {
    switch (q) {
        case QualityPreset::VeryHigh: return 18;
        case QualityPreset::High:     return 21;
        case QualityPreset::Medium:   return 25;
        case QualityPreset::Compact:  return 29;
    }
    return 21;
}

bool ContainerSupportsFaststart(const std::wstring& extLower) {
    return extLower == L".mp4" || extLower == L".mov" || extLower == L".m4v";
}

bool ContainerIsMp4Family(const std::wstring& extLower) {
    return extLower == L".mp4" || extLower == L".mov" || extLower == L".m4v";
}

std::wstring MakeTempConcatFilePath() {
    wchar_t tempDir[MAX_PATH * 2]{};
    DWORD len = GetTempPathW(static_cast<DWORD>(std::size(tempDir)), tempDir);
    std::wstring dir = (len > 0) ? std::wstring(tempDir, len) : L".\\";
    wchar_t name[128];
    std::swprintf(name, 128, L"videox_concat_%lu_%llu.txt",
                  static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(GetTickCount64()));
    return (std::filesystem::path(dir) / name).wstring();
}

std::string EscapeForConcatFile(const std::wstring& path) {
    std::string u8 = WideToUtf8(path);
    // Use forward slashes which FFmpeg concat demuxer handles cleanly on Windows
    std::replace(u8.begin(), u8.end(), '\\', '/');
    std::string escaped;
    escaped.reserve(u8.size() + 16);
    for (char c : u8) {
        if (c == '\'') {
            escaped += "'\\''";
        } else {
            escaped.push_back(c);
        }
    }
    return escaped;
}

} // namespace

std::wstring MediaInfo::ResolutionText() const {
    if (!hasVideo || width <= 0 || height <= 0) return L"-";
    wchar_t buf[64];
    if (fps > 0.1) {
        std::swprintf(buf, 64, L"%dx%d @ %.2f fps", width, height, fps);
    } else {
        std::swprintf(buf, 64, L"%dx%d", width, height);
    }
    return buf;
}

std::wstring MediaInfo::SummaryText() const {
    if (!valid) {
        return error.empty() ? L"Dosya bilgisi okunamadı." : error;
    }
    std::wostringstream ss;
    ss << L"Süre: " << FormatDuration(durationSec, true)
       << L"  |  Boyut: " << FormatFileSize(fileSizeBytes);
    if (hasVideo) {
        ss << L"  |  Video: " << videoCodec << L" (" << ResolutionText() << L")";
    }
    if (hasAudio) {
        ss << L"  |  Ses: " << audioCodec;
        if (audioChannels > 0) {
            ss << L" (" << audioChannels << L" ch)";
        }
    } else {
        ss << L"  |  Ses: Yok";
    }
    return ss.str();
}

std::wstring QuoteWindowsArg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    bool needsQuotes = false;
    for (wchar_t c : arg) {
        if (c == L' ' || c == L'\t' || c == L'"' || c == L'\n' || c == L'\v') {
            needsQuotes = true;
            break;
        }
    }
    if (!needsQuotes) return arg;

    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::wstring BuildCommandLine(const std::wstring& exePath, const std::vector<std::wstring>& args) {
    std::wstring cmd = QuoteWindowsArg(exePath);
    for (const auto& a : args) {
        cmd.push_back(L' ');
        cmd += QuoteWindowsArg(a);
    }
    return cmd;
}

std::wstring LoadSavedCustomFFmpegPath() {
    std::wstring iniPath = ResolveIncludePath(L"videox_settings.ini");
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetPrivateProfileStringW(L"FFmpeg", L"CustomPath", L"", buf,
                                       static_cast<DWORD>(std::size(buf)), iniPath.c_str());
    if (n > 0) {
        std::wstring saved(buf, n);
        if (FileExistsW(saved)) return saved;
    }
    return L"";
}

void SaveCustomFFmpegPath(const std::wstring& path) {
    std::wstring iniPath = ResolveIncludePath(L"videox_settings.ini");
    WritePrivateProfileStringW(L"FFmpeg", L"CustomPath", path.c_str(), iniPath.c_str());
}

FFmpegEnv DetectFFmpegEnvironment(const std::wstring& customFfmpegPath) {
    InitializeIncludeRuntime();

    FFmpegEnv env;
    LoadAndVerifyIncludeFFmpegDlls(env);

    std::vector<std::wstring> candidates;
    if (!customFfmpegPath.empty()) {
        candidates.push_back(customFfmpegPath);
    } else {
        std::wstring saved = LoadSavedCustomFFmpegPath();
        if (!saved.empty()) candidates.push_back(saved);
    }

    // Priority #1: Centralized include\ directory (FFmpeg shared DLL runtime)
    if (!env.includeDir.empty()) {
        candidates.push_back((std::filesystem::path(env.includeDir) / L"ffmpeg.exe").wstring());
    }

    std::wstring exeDir = GetExeDirectory();
    if (!exeDir.empty()) {
        candidates.push_back((std::filesystem::path(exeDir) / L"ffmpeg.exe").wstring());
        candidates.push_back((std::filesystem::path(exeDir) / L"ffmpeg" / L"ffmpeg.exe").wstring());
    }

    std::wstring onPath = FindExecutableOnPath(L"ffmpeg.exe");
    if (!onPath.empty()) candidates.push_back(onPath);

    candidates.push_back(L"C:\\ffmpeg\\dll\\ffmpeg.exe");
    candidates.push_back(L"C:\\ffmpeg\\ffmpeg.exe");
    candidates.push_back(L"C:\\ffmpeg\\bin\\ffmpeg.exe");
    candidates.push_back(L"C:\\Program Files\\ffmpeg\\bin\\ffmpeg.exe");

    for (const auto& c : candidates) {
        if (FileExistsW(c)) {
            env.ffmpegPath = c;
            env.ffmpegFound = true;
            break;
        }
    }

    if (env.ffmpegFound && !env.includeDir.empty()) {
        env.runningFromInclude = AreSamePath(
            std::filesystem::path(env.ffmpegPath).parent_path().wstring(),
            env.includeDir);
    }

    // Locate ffprobe right next to ffmpeg first (i.e., include\ffprobe.exe)
    std::vector<std::wstring> probeCandidates;
    if (env.ffmpegFound) {
        auto dir = std::filesystem::path(env.ffmpegPath).parent_path();
        probeCandidates.push_back((dir / L"ffprobe.exe").wstring());
    }
    if (!env.includeDir.empty()) {
        probeCandidates.push_back((std::filesystem::path(env.includeDir) / L"ffprobe.exe").wstring());
    }
    std::wstring probeOnPath = FindExecutableOnPath(L"ffprobe.exe");
    if (!probeOnPath.empty()) probeCandidates.push_back(probeOnPath);
    probeCandidates.push_back(L"C:\\ffmpeg\\dll\\ffprobe.exe");
    probeCandidates.push_back(L"C:\\ffmpeg\\ffprobe.exe");
    probeCandidates.push_back(L"C:\\ffmpeg\\bin\\ffprobe.exe");

    for (const auto& c : probeCandidates) {
        if (FileExistsW(c)) {
            env.ffprobePath = c;
            env.ffprobeFound = true;
            break;
        }
    }

    if (env.ffmpegFound) {
        std::string outS, errS;
        int code = -1;
        if (RunCaptureProcess(env.ffmpegPath, {L"-version"}, outS, errS, code, 5000) && code == 0) {
            auto nl = outS.find('\n');
            std::string firstLine = TrimAscii(nl == std::string::npos ? outS : outS.substr(0, nl));
            env.versionLine = Utf8ToWide(firstLine);
        }
        // Probe real GPU NVENC availability
        env.hasNvencH264 = TestEncoderWorks(env.ffmpegPath, L"h264_nvenc");
        env.hasNvencHevc = TestEncoderWorks(env.ffmpegPath, L"hevc_nvenc");
    }

    return env;
}

FFmpegEnv GetCurrentFFmpegEnv() {
    std::lock_guard<std::mutex> lk(g_envMutex);
    return g_currentEnv;
}

void SetCurrentFFmpegEnv(const FFmpegEnv& env) {
    std::lock_guard<std::mutex> lk(g_envMutex);
    g_currentEnv = env;
}

MediaInfo ProbeMedia(const std::wstring& filePath, const FFmpegEnv& env) {
    MediaInfo info;
    info.filePath = filePath;

    if (!FileExistsW(filePath)) {
        info.error = L"Dosya bulunamadı.";
        return info;
    }

    std::error_code ec;
    info.fileSizeBytes = std::filesystem::file_size(std::filesystem::path(filePath), ec);

    if (!env.ffprobeFound) {
        info.error = L"ffprobe.exe bulunamadı.";
        return info;
    }

    std::vector<std::wstring> args = {
        L"-v", L"error",
        L"-show_entries", L"format=duration,size,format_name:stream=codec_type,codec_name,width,height,r_frame_rate,avg_frame_rate,channels,sample_rate,duration",
        L"-of", L"default=noprint_wrappers=0",
        filePath
    };

    std::string outS, errS;
    int code = -1;
    if (!RunCaptureProcess(env.ffprobePath, args, outS, errS, code, 15000) || code != 0) {
        info.error = L"Medya dosyası analiz edilemedi.";
        if (!errS.empty()) {
            info.error += L" (" + Utf8ToWide(TrimAscii(errS)) + L")";
        }
        return info;
    }

    enum class Section { None, Stream, Format };
    Section sec = Section::None;
    std::map<std::string, std::string> kv;
    double streamFallbackDuration = 0.0;

    auto commitSection = [&]() {
        if (sec == Section::Stream) {
            std::string type = kv["codec_type"];
            if (type == "video" && !info.hasVideo) {
                // Skip attached cover art pictures (mjpeg/png with 0 or 90000 fps) if we want primary video,
                // though if it's the only video stream we still accept it.
                info.hasVideo = true;
                info.videoCodec = Utf8ToWide(kv["codec_name"]);
                try { info.width = std::stoi(kv["width"]); } catch (...) {}
                try { info.height = std::stoi(kv["height"]); } catch (...) {}
                double fpsAvg = ParseFraction(kv["avg_frame_rate"]);
                double fpsR   = ParseFraction(kv["r_frame_rate"]);
                info.fps = (fpsAvg > 0.1 && fpsAvg <= 240.0) ? fpsAvg : ((fpsR > 0.1 && fpsR <= 240.0) ? fpsR : 0.0);
                try {
                    double sd = std::stod(kv["duration"]);
                    if (sd > streamFallbackDuration) streamFallbackDuration = sd;
                } catch (...) {}
            } else if (type == "audio" && !info.hasAudio) {
                info.hasAudio = true;
                info.audioCodec = Utf8ToWide(kv["codec_name"]);
                try { info.audioChannels = std::stoi(kv["channels"]); } catch (...) {}
                try { info.sampleRate = std::stoi(kv["sample_rate"]); } catch (...) {}
                try {
                    double sd = std::stod(kv["duration"]);
                    if (sd > streamFallbackDuration) streamFallbackDuration = sd;
                } catch (...) {}
            }
        } else if (sec == Section::Format) {
            info.formatName = Utf8ToWide(kv["format_name"]);
            try {
                double d = std::stod(kv["duration"]);
                if (std::isfinite(d) && d > 0.0) info.durationSec = d;
            } catch (...) {}
            if (info.fileSizeBytes == 0) {
                try { info.fileSizeBytes = std::stoull(kv["size"]); } catch (...) {}
            }
        }
        kv.clear();
    };

    std::istringstream iss(outS);
    std::string line;
    while (std::getline(iss, line)) {
        line = TrimAscii(line);
        if (line.empty()) continue;
        if (line == "[STREAM]") {
            commitSection();
            sec = Section::Stream;
        } else if (line == "[/STREAM]") {
            commitSection();
            sec = Section::None;
        } else if (line == "[FORMAT]") {
            commitSection();
            sec = Section::Format;
        } else if (line == "[/FORMAT]") {
            commitSection();
            sec = Section::None;
        } else {
            auto eq = line.find('=');
            if (eq != std::string::npos) {
                std::string k = line.substr(0, eq);
                std::string v = line.substr(eq + 1);
                if (v != "N/A") {
                    kv[k] = v;
                }
            }
        }
    }
    commitSection();

    if (info.durationSec <= 0.0 && streamFallbackDuration > 0.0) {
        info.durationSec = streamFallbackDuration;
    }

    info.valid = (info.hasVideo || info.hasAudio);
    if (!info.valid) {
        info.error = L"Dosyada geçerli video veya ses akışı bulunamadı.";
    }
    return info;
}

MergeCompatibility CheckMergeCompatibility(const std::vector<MediaInfo>& clips) {
    MergeCompatibility res;
    if (clips.size() < 2) {
        res.fastCopySafe = true;
        res.summary = L"Birleştirme için en az 2 video ekleyin.";
        return res;
    }

    const auto& first = clips[0];
    bool diffCodec = false;
    bool diffRes = false;
    bool diffAudioPresence = false;
    bool diffAudioCodec = false;
    bool diffFps = false;

    for (size_t i = 1; i < clips.size(); ++i) {
        const auto& c = clips[i];
        if (!c.valid) continue;
        if (ToLowerWide(c.videoCodec) != ToLowerWide(first.videoCodec)) diffCodec = true;
        if (c.width != first.width || c.height != first.height) diffRes = true;
        if (c.hasAudio != first.hasAudio) diffAudioPresence = true;
        if (c.hasAudio && first.hasAudio && ToLowerWide(c.audioCodec) != ToLowerWide(first.audioCodec)) diffAudioCodec = true;
        if (c.fps > 0.1 && first.fps > 0.1 && std::abs(c.fps - first.fps) > 1.5) diffFps = true;
    }

    if (!diffCodec && !diffRes && !diffAudioPresence && !diffAudioCodec && !diffFps) {
        res.fastCopySafe = true;
        res.summary = L"✓ Tüm videolar aynı formatta — Hızlı Kayıpsız Birleştirme (-c copy) güvenle kullanılabilir!";
        return res;
    }

    res.fastCopySafe = false;
    std::wstring reasons;
    if (diffRes) reasons += L"çözünürlük, ";
    if (diffCodec) reasons += L"video codec, ";
    if (diffAudioPresence) reasons += L"ses varlığı, ";
    if (diffAudioCodec) reasons += L"ses codec, ";
    if (diffFps) reasons += L"FPS, ";
    if (reasons.size() >= 2) reasons.resize(reasons.size() - 2);

    res.summary = L"⚠ Farklı " + reasons + L" tespit edildi — Hatasız sonuç için 'Uyumlu Birleştirme (Yeniden Kodla)' önerilir!";
    return res;
}

std::wstring FormatExtension(ConvertFormat fmt) {
    switch (fmt) {
        case ConvertFormat::MP4:  return L".mp4";
        case ConvertFormat::MKV:  return L".mkv";
        case ConvertFormat::MOV:  return L".mov";
        case ConvertFormat::AVI:  return L".avi";
        case ConvertFormat::WEBM: return L".webm";
        case ConvertFormat::GIF:  return L".gif";
        case ConvertFormat::MP3:  return L".mp3";
        case ConvertFormat::WAV:  return L".wav";
        case ConvertFormat::M4A:  return L".m4a";
    }
    return L".mp4";
}

bool IsAudioOnlyFormat(ConvertFormat fmt) {
    return fmt == ConvertFormat::MP3 || fmt == ConvertFormat::WAV || fmt == ConvertFormat::M4A;
}

BuiltCommand BuildSplitCommand(const SplitOptions& opts, const MediaInfo& info, const FFmpegEnv& env) {
    BuiltCommand cmd;

    if (!FileExistsW(opts.inputPath)) {
        cmd.error = L"Kaynak video dosyası bulunamadı.";
        return cmd;
    }
    if (opts.outputPath.empty()) {
        cmd.error = L"Çıkış yolu belirtilmedi.";
        return cmd;
    }

    std::filesystem::path inPath(opts.inputPath);
    std::wstring inExtLower = ToLowerWide(inPath.extension().wstring());
    if (inExtLower.empty()) inExtLower = L".mp4";

    auto appendVideoEncodeArgs = [&](std::vector<std::wstring>& a, double forceKeyframeEverySec) {
        if (opts.useGpu && env.hasNvencH264) {
            a.insert(a.end(), {L"-c:v", L"h264_nvenc", L"-preset", L"p4", L"-rc", L"vbr", L"-cq", L"20", L"-b:v", L"0", L"-forced-idr", L"1"});
        } else {
            a.insert(a.end(), {L"-c:v", L"libx264", L"-preset", L"veryfast", L"-crf", L"20"});
        }
        a.insert(a.end(), {L"-pix_fmt", L"yuv420p"});
        if (forceKeyframeEverySec > 0.0) {
            std::wstring expr = L"expr:gte(t,n_forced*" + FormatSecondsForFFmpeg(forceKeyframeEverySec) + L")";
            a.insert(a.end(), {L"-force_key_frames", expr});
        }
        if (info.hasAudio) {
            a.insert(a.end(), {L"-c:a", L"aac", L"-b:a", L"192k"});
        }
    };

    cmd.args = {L"-y", L"-hide_banner", L"-nostdin", L"-v", L"error", L"-progress", L"pipe:1", L"-nostats"};

    if (opts.mode == SplitMode::Range) {
        if (AreSamePath(opts.inputPath, opts.outputPath)) {
            cmd.error = L"Çıkış dosyası kaynak video ile aynı olamaz! Farklı bir ad seçin.";
            return cmd;
        }
        if (opts.startSec < 0.0) {
            cmd.error = L"Başlangıç zamanı negatif olamaz.";
            return cmd;
        }
        if (opts.endSec <= opts.startSec) {
            cmd.error = L"Bitiş zamanı başlangıç zamanından büyük olmalıdır.";
            return cmd;
        }
        if (info.valid && info.durationSec > 0.0 && opts.startSec >= info.durationSec) {
            cmd.error = L"Başlangıç zamanı video süresinden büyük veya eşit olamaz.";
            return cmd;
        }

        double clipDur = opts.endSec - opts.startSec;
        if (info.valid && info.durationSec > 0.0 && opts.endSec > info.durationSec) {
            clipDur = info.durationSec - opts.startSec;
        }
        if (clipDur <= 0.05) {
            cmd.error = L"Kesilecek aralık çok kısa.";
            return cmd;
        }

        // Fast seeking before -i (accurate in re-encode mode too in modern FFmpeg)
        cmd.args.insert(cmd.args.end(), {
            L"-ss", FormatSecondsForFFmpeg(opts.startSec),
            L"-i", opts.inputPath,
            L"-t", FormatSecondsForFFmpeg(clipDur),
            L"-map", L"0:v:0?", L"-map", L"0:a?", L"-dn"
        });

        std::wstring outExtLower = ToLowerWide(std::filesystem::path(opts.outputPath).extension().wstring());
        if (opts.fastCopy) {
            cmd.args.insert(cmd.args.end(), {L"-c", L"copy", L"-avoid_negative_ts", L"make_zero"});
        } else {
            appendVideoEncodeArgs(cmd.args, 0.0);
        }

        if (ContainerSupportsFaststart(outExtLower)) {
            cmd.args.insert(cmd.args.end(), {L"-movflags", L"+faststart"});
        }

        cmd.args.push_back(opts.outputPath);
        cmd.expectedDurationSec = clipDur;
        cmd.primaryOutputPath = opts.outputPath;
        cmd.description = opts.fastCopy ? L"Aralık Kesme (Hızlı Kayıpsız)" : L"Aralık Kesme (Kare Hassas)";
        cmd.ok = true;
        return cmd;
    }

    // Multi-part modes: EqualDuration or EqualParts
    std::filesystem::path outDir(opts.outputPath);
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (ec) {
        cmd.error = L"Çıkış klasörü oluşturulamadı: " + opts.outputPath;
        return cmd;
    }

    std::wstring outExt = opts.fastCopy ? inExtLower : L".mp4";
    std::wstring pattern = (outDir / (inPath.stem().wstring() + L"_parca_%03d" + outExt)).wstring();

    if (opts.mode == SplitMode::EqualDuration) {
        if (opts.segmentSec < 1.0) {
            cmd.error = L"Parça süresi en az 1 saniye olmalıdır.";
            return cmd;
        }

        cmd.args.insert(cmd.args.end(), {
            L"-i", opts.inputPath,
            L"-map", L"0:v:0?", L"-map", L"0:a?", L"-dn"
        });

        if (opts.fastCopy) {
            cmd.args.insert(cmd.args.end(), {L"-c", L"copy"});
        } else {
            appendVideoEncodeArgs(cmd.args, opts.segmentSec);
        }

        cmd.args.insert(cmd.args.end(), {
            L"-f", L"segment",
            L"-segment_time", FormatSecondsForFFmpeg(opts.segmentSec),
            L"-reset_timestamps", L"1",
            L"-segment_start_number", L"1"
        });

        if (ContainerSupportsFaststart(outExt)) {
            cmd.args.insert(cmd.args.end(), {L"-segment_format_options", L"movflags=+faststart"});
        }

        cmd.args.push_back(pattern);
        cmd.expectedDurationSec = info.durationSec;
        cmd.primaryOutputPath = outDir.wstring();
        cmd.description = L"Eşit Süreli Bölme";
        cmd.ok = true;
        return cmd;
    }

    // EqualParts (N parts)
    if (opts.numParts < 2 || opts.numParts > 500) {
        cmd.error = L"Parça sayısı 2 ile 500 arasında olmalıdır.";
        return cmd;
    }
    if (!info.valid || info.durationSec < 2.0) {
        cmd.error = L"Video süresi eşit parçalara bölmek için tespit edilemedi veya çok kısa.";
        return cmd;
    }

    double partDur = info.durationSec / static_cast<double>(opts.numParts);
    if (partDur < 0.5) {
        cmd.error = L"Seçilen parça sayısı bu video süresi için çok fazla.";
        return cmd;
    }

    // Build explicit N-1 split points so FFmpeg produces strictly N parts (no tiny N+1 tail)
    std::wstring segTimes;
    for (int i = 1; i < opts.numParts; ++i) {
        if (i > 1) segTimes += L",";
        segTimes += FormatSecondsForFFmpeg(partDur * static_cast<double>(i));
    }

    cmd.args.insert(cmd.args.end(), {
        L"-i", opts.inputPath,
        L"-map", L"0:v:0?", L"-map", L"0:a?", L"-dn"
    });

    if (opts.fastCopy) {
        cmd.args.insert(cmd.args.end(), {L"-c", L"copy"});
    } else {
        appendVideoEncodeArgs(cmd.args, 0.0);
        // Force keyframes at exact segment boundaries
        cmd.args.insert(cmd.args.end(), {L"-force_key_frames", segTimes});
    }

    cmd.args.insert(cmd.args.end(), {
        L"-f", L"segment",
        L"-segment_times", segTimes,
        L"-reset_timestamps", L"1",
        L"-segment_start_number", L"1"
    });

    if (ContainerSupportsFaststart(outExt)) {
        cmd.args.insert(cmd.args.end(), {L"-segment_format_options", L"movflags=+faststart"});
    }

    cmd.args.push_back(pattern);
    cmd.expectedDurationSec = info.durationSec;
    cmd.primaryOutputPath = outDir.wstring();
    cmd.description = L"Eşit Sayıda Bölme (" + std::to_wstring(opts.numParts) + L" parça)";
    cmd.ok = true;
    return cmd;
}

BuiltCommand BuildMergeCommand(const MergeOptions& opts, const std::vector<MediaInfo>& infos, const FFmpegEnv& env) {
    BuiltCommand cmd;

    if (opts.inputPaths.size() < 2) {
        cmd.error = L"Birleştirmek için en az 2 video dosyası ekleyin.";
        return cmd;
    }
    if (opts.outputPath.empty()) {
        cmd.error = L"Çıkış dosya yolu belirtilmedi.";
        return cmd;
    }

    double totalDuration = 0.0;
    for (size_t i = 0; i < opts.inputPaths.size(); ++i) {
        if (!FileExistsW(opts.inputPaths[i])) {
            cmd.error = L"Dosya bulunamadı: " + opts.inputPaths[i];
            return cmd;
        }
        if (AreSamePath(opts.inputPaths[i], opts.outputPath)) {
            cmd.error = L"Çıkış dosyası kaynak videolardan biriyle aynı olamaz!";
            return cmd;
        }
        if (i < infos.size() && infos[i].durationSec > 0.0) {
            totalDuration += infos[i].durationSec;
        }
    }

    std::wstring outExtLower = ToLowerWide(std::filesystem::path(opts.outputPath).extension().wstring());
    if (outExtLower.empty()) outExtLower = L".mp4";

    cmd.args = {L"-y", L"-hide_banner", L"-nostdin", L"-v", L"error", L"-progress", L"pipe:1", L"-nostats"};

    if (opts.mode == MergeMode::FastCopy) {
        // Write UTF-8 (no BOM) concat demuxer list file
        std::wstring listPath = MakeTempConcatFilePath();
        {
            std::ofstream ofs(std::filesystem::path(listPath), std::ios::binary | std::ios::trunc);
            if (!ofs) {
                cmd.error = L"Geçici birleştirme listesi dosyası oluşturulamadı.";
                return cmd;
            }
            for (const auto& p : opts.inputPaths) {
                ofs << "file '" << EscapeForConcatFile(p) << "'\n";
            }
        }

        cmd.args.insert(cmd.args.end(), {
            L"-f", L"concat",
            L"-safe", L"0",
            L"-i", listPath,
            L"-map", L"0:v:0?", L"-map", L"0:a?", L"-dn",
            L"-c", L"copy"
        });
        if (ContainerSupportsFaststart(outExtLower)) {
            cmd.args.insert(cmd.args.end(), {L"-movflags", L"+faststart"});
        }
        cmd.args.push_back(opts.outputPath);

        cmd.tempFileToCleanup = listPath;
        cmd.expectedDurationSec = totalDuration;
        cmd.primaryOutputPath = opts.outputPath;
        cmd.description = L"Hızlı Birleştirme (Kayıpsız)";
        cmd.ok = true;
        return cmd;
    }

    // Compatible Re-encode mode using filter_complex
    // Determine target resolution & fps
    int targetW = 1920, targetH = 1080;
    double targetFps = 30.0;
    bool anyHasAudio = false;

    for (const auto& m : infos) {
        if (m.hasAudio) anyHasAudio = true;
    }

    switch (opts.targetRes) {
        case MergeTargetRes::AutoFirstVideo:
            if (!infos.empty() && infos[0].width > 0 && infos[0].height > 0) {
                targetW = MakeEven(infos[0].width);
                targetH = MakeEven(infos[0].height);
            }
            break;
        case MergeTargetRes::Res1080p: targetW = 1920; targetH = 1080; break;
        case MergeTargetRes::Res720p:  targetW = 1280; targetH = 720;  break;
        case MergeTargetRes::Res480p:  targetW = 854;  targetH = 480;  break;
    }

    if (!infos.empty() && infos[0].fps >= 15.0 && infos[0].fps <= 60.0) {
        targetFps = std::round(infos[0].fps);
    }

    for (const auto& p : opts.inputPaths) {
        cmd.args.insert(cmd.args.end(), {L"-i", p});
    }

    std::wostringstream fc;
    std::wostringstream concatInputs;
    const size_t n = opts.inputPaths.size();

    for (size_t i = 0; i < n; ++i) {
        fc << L"[" << i << L":v:0]"
           << L"scale=" << targetW << L":" << targetH << L":force_original_aspect_ratio=decrease,"
           << L"pad=" << targetW << L":" << targetH << L":(ow-iw)/2:(oh-ih)/2:black,"
           << L"setsar=1,fps=" << static_cast<int>(targetFps) << L",format=yuv420p"
           << L"[v" << i << L"];";

        bool clipHasAudio = (i < infos.size()) ? infos[i].hasAudio : true;
        double clipDur = (i < infos.size() && infos[i].durationSec > 0.05) ? infos[i].durationSec : 1.0;

        if (anyHasAudio) {
            if (clipHasAudio) {
                fc << L"[" << i << L":a:0]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo[a" << i << L"];";
            } else {
                fc << L"anullsrc=r=48000:cl=stereo:d=" << FormatSecondsForFFmpeg(clipDur) << L"[a" << i << L"];";
            }
            concatInputs << L"[v" << i << L"][a" << i << L"]";
        } else {
            concatInputs << L"[v" << i << L"]";
        }
    }

    if (anyHasAudio) {
        fc << concatInputs.str() << L"concat=n=" << n << L":v=1:a=1[outv][outa]";
    } else {
        fc << concatInputs.str() << L"concat=n=" << n << L":v=1:a=0[outv]";
    }

    cmd.args.insert(cmd.args.end(), {L"-filter_complex", fc.str(), L"-map", L"[outv]"});
    if (anyHasAudio) {
        cmd.args.insert(cmd.args.end(), {L"-map", L"[outa]"});
    }

    std::wstring crfStr = std::to_wstring(opts.crf);
    if (opts.useGpu && env.hasNvencH264) {
        cmd.args.insert(cmd.args.end(), {L"-c:v", L"h264_nvenc", L"-preset", L"p4", L"-rc", L"vbr", L"-cq", crfStr, L"-b:v", L"0"});
    } else {
        cmd.args.insert(cmd.args.end(), {L"-c:v", L"libx264", L"-preset", L"fast", L"-crf", crfStr});
    }
    cmd.args.insert(cmd.args.end(), {L"-pix_fmt", L"yuv420p"});

    if (anyHasAudio) {
        cmd.args.insert(cmd.args.end(), {L"-c:a", L"aac", L"-b:a", L"192k"});
    }
    if (ContainerSupportsFaststart(outExtLower)) {
        cmd.args.insert(cmd.args.end(), {L"-movflags", L"+faststart"});
    }

    cmd.args.push_back(opts.outputPath);
    cmd.expectedDurationSec = totalDuration;
    cmd.primaryOutputPath = opts.outputPath;
    cmd.description = L"Uyumlu Birleştirme (Yeniden Kodlama)";
    cmd.ok = true;
    return cmd;
}

BuiltCommand BuildConvertCommand(const ConvertOptions& opts, const MediaInfo& info, const FFmpegEnv& env) {
    BuiltCommand cmd;

    if (!FileExistsW(opts.inputPath)) {
        cmd.error = L"Kaynak dosya bulunamadı.";
        return cmd;
    }
    if (opts.outputPath.empty()) {
        cmd.error = L"Çıkış dosya yolu belirtilmedi.";
        return cmd;
    }
    if (AreSamePath(opts.inputPath, opts.outputPath)) {
        cmd.error = L"Çıkış dosyası kaynak dosya ile aynı olamaz! Farklı bir dosya adı seçin.";
        return cmd;
    }

    cmd.args = {L"-y", L"-hide_banner", L"-nostdin", L"-v", L"error", L"-progress", L"pipe:1", L"-nostats", L"-i", opts.inputPath};
    cmd.expectedDurationSec = info.durationSec;
    cmd.primaryOutputPath = opts.outputPath;

    // 1) Audio-only output formats (MP3, WAV, M4A)
    if (IsAudioOnlyFormat(opts.format)) {
        if (info.valid && !info.hasAudio) {
            cmd.error = L"Kaynak dosyada ses akışı bulunamadı!";
            return cmd;
        }
        cmd.args.insert(cmd.args.end(), {L"-vn", L"-map", L"0:a:0"});
        switch (opts.format) {
            case ConvertFormat::MP3:
                cmd.args.insert(cmd.args.end(), {L"-c:a", L"libmp3lame", L"-b:a", L"192k"});
                cmd.description = L"Ses Dönüştürme (MP3)";
                break;
            case ConvertFormat::WAV:
                cmd.args.insert(cmd.args.end(), {L"-c:a", L"pcm_s16le"});
                cmd.description = L"Ses Dönüştürme (WAV)";
                break;
            case ConvertFormat::M4A:
                cmd.args.insert(cmd.args.end(), {L"-c:a", L"aac", L"-b:a", L"192k"});
                cmd.description = L"Ses Dönüştürme (M4A)";
                break;
            default: break;
        }
        cmd.args.push_back(opts.outputPath);
        cmd.ok = true;
        return cmd;
    }

    // Target scale filter width (keeps aspect ratio, forces even height via -2)
    auto getScaleFilter = [&](bool forGif) -> std::wstring {
        int maxW = 0;
        switch (opts.resolution) {
            case ResolutionChoice::Original:  maxW = forGif ? 640 : 0; break;
            case ResolutionChoice::UHD_4K:    maxW = 3840; break;
            case ResolutionChoice::FHD_1080:  maxW = 1920; break;
            case ResolutionChoice::HD_720:    maxW = 1280; break;
            case ResolutionChoice::SD_480:    maxW = 854;  break;
            case ResolutionChoice::Small_360: maxW = 640;  break;
        }
        if (maxW <= 0) return L"";
        if (forGif) {
            return L"scale='min(" + std::to_wstring(maxW) + L",iw)':-1:flags=lanczos";
        }
        return L"scale='min(" + std::to_wstring(maxW) + L",iw)':-2:flags=lanczos";
    };

    // 2) Animated GIF (high quality 2-stage palette filter)
    if (opts.format == ConvertFormat::GIF) {
        int gifFps = (opts.targetFps > 0 && opts.targetFps <= 30) ? opts.targetFps : 15;
        std::wstring scaleF = getScaleFilter(true);
        std::wstring vf = L"fps=" + std::to_wstring(gifFps) + L"," + scaleF +
                          L",split[s0][s1];[s0]palettegen=stats_mode=diff[p];[s1][p]paletteuse=dither=bayer:bayer_scale=3";
        cmd.args.insert(cmd.args.end(), {L"-an", L"-vf", vf, opts.outputPath});
        cmd.description = L"GIF Dönüştürme";
        cmd.ok = true;
        return cmd;
    }

    std::wstring outExtLower = ToLowerWide(std::filesystem::path(opts.outputPath).extension().wstring());
    if (outExtLower.empty()) outExtLower = FormatExtension(opts.format);

    // 3) Lossless Remux (CopyStream)
    if (opts.videoCodec == VideoCodecChoice::CopyStream) {
        if (opts.resolution != ResolutionChoice::Original || opts.targetFps > 0) {
            cmd.error = L"Kayıpsız Kopyalama (Remux) modunda çözünürlük veya FPS değiştirilemez. Yeniden kodlama codec'i seçin veya Orijinali Koru yapın.";
            return cmd;
        }
        cmd.args.insert(cmd.args.end(), {L"-map", L"0:v:0?"});
        if (opts.audio == AudioChoice::Mute) {
            cmd.args.push_back(L"-an");
        } else {
            cmd.args.insert(cmd.args.end(), {L"-map", L"0:a?"});
            if (opts.audio == AudioChoice::Copy) {
                cmd.args.insert(cmd.args.end(), {L"-c:a", L"copy"});
            } else if (opts.audio == AudioChoice::Aac192) {
                cmd.args.insert(cmd.args.end(), {L"-c:a", L"aac", L"-b:a", L"192k"});
            } else {
                cmd.args.insert(cmd.args.end(), {L"-c:a", L"aac", L"-b:a", L"128k"});
            }
        }
        cmd.args.insert(cmd.args.end(), {L"-dn", L"-c:v", L"copy"});
        if (ContainerSupportsFaststart(outExtLower)) {
            cmd.args.insert(cmd.args.end(), {L"-movflags", L"+faststart"});
        }
        cmd.args.push_back(opts.outputPath);
        cmd.description = L"Hızlı Konteyner Dönüştürme (Remux)";
        cmd.ok = true;
        return cmd;
    }

    // 4) Full Video Transcode
    cmd.args.insert(cmd.args.end(), {L"-map", L"0:v:0?"});
    if (opts.audio != AudioChoice::Mute) {
        cmd.args.insert(cmd.args.end(), {L"-map", L"0:a?"});
    } else {
        cmd.args.push_back(L"-an");
    }
    cmd.args.push_back(L"-dn");

    // Video filters (scale + fps + even dimensions safety)
    std::wstring vf;
    std::wstring scaleF = getScaleFilter(false);
    if (!scaleF.empty()) {
        vf = scaleF;
    } else {
        // Ensure even dimensions so libx264/nvenc never fail on odd-dimension inputs
        vf = L"scale=trunc(iw/2)*2:trunc(ih/2)*2";
    }
    if (opts.targetFps > 0) {
        vf += L",fps=" + std::to_wstring(opts.targetFps);
    }
    cmd.args.insert(cmd.args.end(), {L"-vf", vf});

    int crf = QualityToCrf(opts.quality);
    std::wstring crfStr = std::to_wstring(crf);

    // Resolve Auto video codec based on container + GPU availability
    VideoCodecChoice resolvedCodec = opts.videoCodec;
    if (resolvedCodec == VideoCodecChoice::Auto) {
        if (opts.format == ConvertFormat::WEBM) {
            resolvedCodec = VideoCodecChoice::VP9;
        } else if (opts.format == ConvertFormat::AVI) {
            resolvedCodec = VideoCodecChoice::Auto; // handled specially as mpeg4 below
        } else {
            resolvedCodec = env.hasNvencH264 ? VideoCodecChoice::H264Nvenc : VideoCodecChoice::H264Cpu;
        }
    }

    // Fallback gracefully if user explicitly picked NVENC on a non-NVENC machine
    if (resolvedCodec == VideoCodecChoice::H264Nvenc && !env.hasNvencH264) {
        resolvedCodec = VideoCodecChoice::H264Cpu;
    }
    if (resolvedCodec == VideoCodecChoice::H265Nvenc && !env.hasNvencHevc) {
        resolvedCodec = VideoCodecChoice::H265Cpu;
    }

    if (opts.format == ConvertFormat::AVI && opts.videoCodec == VideoCodecChoice::Auto) {
        int qscale = (crf <= 18) ? 2 : (crf <= 21 ? 4 : (crf <= 25 ? 6 : 9));
        cmd.args.insert(cmd.args.end(), {L"-c:v", L"mpeg4", L"-vtag", L"XVID", L"-q:v", std::to_wstring(qscale)});
    } else if (opts.format == ConvertFormat::WEBM || resolvedCodec == VideoCodecChoice::VP9) {
        int vp9Crf = std::min(40, crf + 8);
        cmd.args.insert(cmd.args.end(), {
            L"-c:v", L"libvpx-vp9",
            L"-crf", std::to_wstring(vp9Crf),
            L"-b:v", L"0",
            L"-row-mt", L"1",
            L"-deadline", L"good",
            L"-cpu-used", L"4",
            L"-pix_fmt", L"yuv420p"
        });
    } else if (resolvedCodec == VideoCodecChoice::H264Nvenc) {
        cmd.args.insert(cmd.args.end(), {
            L"-c:v", L"h264_nvenc", L"-preset", L"p4", L"-rc", L"vbr",
            L"-cq", crfStr, L"-b:v", L"0", L"-pix_fmt", L"yuv420p"
        });
    } else if (resolvedCodec == VideoCodecChoice::H265Nvenc) {
        cmd.args.insert(cmd.args.end(), {
            L"-c:v", L"hevc_nvenc", L"-preset", L"p4", L"-rc", L"vbr",
            L"-cq", std::to_wstring(crf + 3), L"-b:v", L"0", L"-pix_fmt", L"yuv420p"
        });
        if (ContainerIsMp4Family(outExtLower)) {
            cmd.args.insert(cmd.args.end(), {L"-tag:v", L"hvc1"});
        }
    } else if (resolvedCodec == VideoCodecChoice::H265Cpu) {
        cmd.args.insert(cmd.args.end(), {
            L"-c:v", L"libx265", L"-preset", L"fast", L"-crf", std::to_wstring(crf + 4),
            L"-pix_fmt", L"yuv420p"
        });
        if (ContainerIsMp4Family(outExtLower)) {
            cmd.args.insert(cmd.args.end(), {L"-tag:v", L"hvc1"});
        }
    } else {
        // Default H.264 CPU
        cmd.args.insert(cmd.args.end(), {
            L"-c:v", L"libx264", L"-preset", L"fast", L"-crf", crfStr,
            L"-pix_fmt", L"yuv420p"
        });
    }

    // Audio codec settings
    if (opts.audio != AudioChoice::Mute) {
        if (opts.format == ConvertFormat::WEBM) {
            cmd.args.insert(cmd.args.end(), {L"-c:a", L"libopus", L"-b:a", L"128k"});
        } else if (opts.format == ConvertFormat::AVI) {
            cmd.args.insert(cmd.args.end(), {L"-c:a", L"libmp3lame", L"-b:a", L"192k"});
        } else if (opts.audio == AudioChoice::Copy) {
            cmd.args.insert(cmd.args.end(), {L"-c:a", L"copy"});
        } else if (opts.audio == AudioChoice::Aac128) {
            cmd.args.insert(cmd.args.end(), {L"-c:a", L"aac", L"-b:a", L"128k"});
        } else {
            cmd.args.insert(cmd.args.end(), {L"-c:a", L"aac", L"-b:a", L"192k"});
        }
    }

    if (ContainerSupportsFaststart(outExtLower)) {
        cmd.args.insert(cmd.args.end(), {L"-movflags", L"+faststart"});
    }

    cmd.args.push_back(opts.outputPath);
    cmd.description = L"Video Dönüştürme (" + ToLowerWide(FormatExtension(opts.format)) + L")";
    cmd.ok = true;
    return cmd;
}

BuiltCommand BuildEnhanceCommand(const EnhanceOptions& opts, const MediaInfo& info, const FFmpegEnv& env) {
    BuiltCommand cmd;

    if (!FileExistsW(opts.inputPath)) {
        cmd.error = L"Kaynak video dosyası bulunamadı.";
        return cmd;
    }
    if (opts.outputPath.empty()) {
        cmd.error = L"Çıkış dosya yolu belirtilmedi.";
        return cmd;
    }
    if (AreSamePath(opts.inputPath, opts.outputPath)) {
        cmd.error = L"Çıkış dosyası kaynak video ile aynı olamaz! Farklı bir dosya adı seçin.";
        return cmd;
    }
    if (info.valid && !info.hasVideo) {
        cmd.error = L"Seçilen dosyada video akışı bulunamadı.";
        return cmd;
    }

    bool anyEffect = (opts.upscale != EnhanceUpscale::KeepOriginal) ||
                     (opts.denoise != EnhanceDenoise::None) ||
                     (opts.sharpen != EnhanceSharpen::None) ||
                     (opts.color != EnhanceColor::Original) ||
                     (opts.audio != EnhanceAudio::CopyOriginal) ||
                     opts.deband || opts.deshake || opts.deinterlace;
    if (!anyEffect) {
        cmd.error = L"En az bir kalite iyileştirme seçeneği (çözünürlük yükseltme, netleştirme, gürültü giderme, renk veya ses) aktif olmalıdır.";
        return cmd;
    }

    // Build ordered video restoration filter chain
    std::vector<std::wstring> vfChain;

    // 1. Deinterlace first (if interlaced/old footage)
    if (opts.deinterlace) {
        vfChain.push_back(L"bwdif=mode=0:parity=-1:deint=1");
    }

    // 2. Stabilization before spatial filtering / scaling
    if (opts.deshake) {
        vfChain.push_back(L"deshake=edge=mirror");
    }

    // 3. Denoise BEFORE upscaling & sharpening so noise is not amplified
    switch (opts.denoise) {
        case EnhanceDenoise::None: break;
        case EnhanceDenoise::Light3D:
            vfChain.push_back(L"hqdn3d=1.5:1.5:4:4");
            break;
        case EnhanceDenoise::Medium3D:
            vfChain.push_back(L"hqdn3d=3.0:2.5:6:5");
            break;
        case EnhanceDenoise::StrongTemporal:
            vfChain.push_back(L"atadenoise=0a=0.03:0b=0.05:1a=0.03:1b=0.05:2a=0.03:2b=0.05");
            break;
        case EnhanceDenoise::DeepNlmeans:
            vfChain.push_back(L"nlmeans=s=2.0:p=5:r=9");
            break;
    }

    // 4. Debanding to remove blocky compression gradients
    if (opts.deband) {
        vfChain.push_back(L"deband=1thr=0.02:2thr=0.02:3thr=0.02:blur=1");
    }

    // 5. High-quality Lanczos upscaling (respecting landscape/portrait orientation & even dimensions)
    bool isPortrait = (info.valid && info.height > info.width && info.width > 0);
    auto makeTargetScale = [&](int longEdge) -> std::wstring {
        if (isPortrait) {
            return L"scale=-2:" + std::to_wstring(longEdge) + L":flags=lanczos+accurate_rnd+full_chroma_int";
        }
        return L"scale=" + std::to_wstring(longEdge) + L":-2:flags=lanczos+accurate_rnd+full_chroma_int";
    };

    switch (opts.upscale) {
        case EnhanceUpscale::KeepOriginal:
            vfChain.push_back(L"scale=trunc(iw/2)*2:trunc(ih/2)*2");
            break;
        case EnhanceUpscale::Upscale1080p:
            vfChain.push_back(makeTargetScale(1920));
            break;
        case EnhanceUpscale::Upscale1440p:
            vfChain.push_back(makeTargetScale(2560));
            break;
        case EnhanceUpscale::Upscale4K:
            vfChain.push_back(makeTargetScale(3840));
            break;
        case EnhanceUpscale::Scale2x:
            vfChain.push_back(L"scale=trunc(iw*2/2)*2:trunc(ih*2/2)*2:flags=lanczos+accurate_rnd+full_chroma_int");
            break;
    }

    // 6. Contrast Adaptive Sharpening (CAS) after scaling for crisp natural edges
    switch (opts.sharpen) {
        case EnhanceSharpen::None: break;
        case EnhanceSharpen::Light:  vfChain.push_back(L"cas=strength=0.25"); break;
        case EnhanceSharpen::Medium: vfChain.push_back(L"cas=strength=0.45"); break;
        case EnhanceSharpen::Strong: vfChain.push_back(L"cas=strength=0.70"); break;
    }

    // 7. Color, contrast & dynamic range enhancement
    switch (opts.color) {
        case EnhanceColor::Original: break;
        case EnhanceColor::NaturalBoost:
            vfChain.push_back(L"eq=contrast=1.06:saturation=1.10:gamma=1.02");
            break;
        case EnhanceColor::Vivid:
            vfChain.push_back(L"eq=contrast=1.12:saturation=1.22:brightness=0.01");
            break;
        case EnhanceColor::BrightenDark:
            vfChain.push_back(L"eq=brightness=0.06:contrast=1.08:gamma=1.22:saturation=1.06");
            break;
        case EnhanceColor::Cinematic:
            vfChain.push_back(L"eq=contrast=1.14:saturation=1.08:gamma=0.96");
            vfChain.push_back(L"colorbalance=rs=0.02:gs=0.00:bs=-0.02:rh=0.02:bh=-0.01");
            break;
    }

    // 8. Guaranteed universal YUV420p pixel format
    vfChain.push_back(L"format=yuv420p");

    std::wstring vfJoined;
    for (size_t i = 0; i < vfChain.size(); ++i) {
        if (i > 0) vfJoined += L",";
        vfJoined += vfChain[i];
    }

    cmd.args = {L"-y", L"-hide_banner", L"-nostdin", L"-v", L"error", L"-progress", L"pipe:1", L"-nostats"};

    double expectedDur = info.durationSec;
    if (opts.previewMode) {
        double start = std::max(0.0, opts.previewStartSec);
        double dur   = std::max(1.0, opts.previewDurationSec);
        if (info.valid && info.durationSec > 0.0) {
            if (start >= info.durationSec - 0.5) start = 0.0;
            dur = std::min(dur, info.durationSec - start);
        }
        cmd.args.insert(cmd.args.end(), {L"-ss", FormatSecondsForFFmpeg(start)});
        cmd.args.insert(cmd.args.end(), {L"-i", opts.inputPath, L"-t", FormatSecondsForFFmpeg(dur)});
        expectedDur = dur;
    } else {
        cmd.args.insert(cmd.args.end(), {L"-i", opts.inputPath});
    }

    cmd.args.insert(cmd.args.end(), {L"-map", L"0:v:0", L"-map", L"0:a?", L"-dn", L"-vf", vfJoined});

    // High-quality video encoding (GPU NVENC preferred when enabled & available)
    int crf = QualityToCrf(opts.quality);
    std::wstring outExtLower = ToLowerWide(std::filesystem::path(opts.outputPath).extension().wstring());
    if (outExtLower.empty()) outExtLower = L".mp4";

    if (opts.useHevc) {
        if (opts.useGpu && env.hasNvencHevc) {
            cmd.args.insert(cmd.args.end(), {
                L"-c:v", L"hevc_nvenc", L"-preset", L"p5", L"-rc", L"vbr",
                L"-cq", std::to_wstring(crf + 2), L"-b:v", L"0", L"-pix_fmt", L"yuv420p"
            });
        } else {
            cmd.args.insert(cmd.args.end(), {
                L"-c:v", L"libx265", L"-preset", L"medium", L"-crf", std::to_wstring(crf + 3),
                L"-pix_fmt", L"yuv420p"
            });
        }
        if (ContainerIsMp4Family(outExtLower)) {
            cmd.args.insert(cmd.args.end(), {L"-tag:v", L"hvc1"});
        }
    } else {
        if (opts.useGpu && env.hasNvencH264) {
            cmd.args.insert(cmd.args.end(), {
                L"-c:v", L"h264_nvenc", L"-preset", L"p5", L"-rc", L"vbr",
                L"-cq", std::to_wstring(crf), L"-b:v", L"0", L"-pix_fmt", L"yuv420p"
            });
        } else {
            cmd.args.insert(cmd.args.end(), {
                L"-c:v", L"libx264", L"-preset", L"medium", L"-crf", std::to_wstring(crf),
                L"-pix_fmt", L"yuv420p"
            });
        }
    }

    // Audio enhancement
    if (!info.valid || info.hasAudio) {
        if (opts.audio == EnhanceAudio::CopyOriginal && !opts.previewMode) {
            cmd.args.insert(cmd.args.end(), {L"-c:a", L"copy"});
        } else if (opts.audio == EnhanceAudio::Loudnorm) {
            cmd.args.insert(cmd.args.end(), {L"-af", L"loudnorm=I=-16:TP=-1.5:LRA=11", L"-c:a", L"aac", L"-b:a", L"192k"});
        } else if (opts.audio == EnhanceAudio::DenoiseAndLoudnorm) {
            cmd.args.insert(cmd.args.end(), {L"-af", L"afftdn=nf=-25,loudnorm=I=-16:TP=-1.5:LRA=11", L"-c:a", L"aac", L"-b:a", L"192k"});
        } else {
            cmd.args.insert(cmd.args.end(), {L"-c:a", L"aac", L"-b:a", L"192k"});
        }
    }

    if (ContainerSupportsFaststart(outExtLower)) {
        cmd.args.insert(cmd.args.end(), {L"-movflags", L"+faststart"});
    }

    cmd.args.push_back(opts.outputPath);
    cmd.expectedDurationSec = expectedDur;
    cmd.primaryOutputPath = opts.outputPath;
    cmd.description = opts.previewMode ? L"Kalite İyileştirme (5 sn Önizleme)" : L"Video Kalite İyileştirme";
    cmd.ok = true;
    return cmd;
}

FFmpegRunner::~FFmpegRunner() {
    Cancel();
}

void FFmpegRunner::Cancel() {
    cancelled_.store(true);
    std::lock_guard<std::mutex> lk(handleMutex_);
    if (hJob_) {
        TerminateJobObject(hJob_, 1);
    } else if (hProcess_) {
        TerminateProcess(hProcess_, 1);
    }
}

RunResult FFmpegRunner::Execute(const std::wstring& ffmpegPath,
                                const BuiltCommand& cmd,
                                ProgressCallback onProgress,
                                LogCallback onLog) {
    RunResult result;
    if (!cmd.ok) {
        result.errorOutput = cmd.error;
        return result;
    }

    auto startTime = std::chrono::steady_clock::now();
    running_.store(true);
    cancelled_.store(false);

    auto cleanupTemp = [&]() {
        if (!cmd.tempFileToCleanup.empty()) {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path(cmd.tempFileToCleanup), ec);
        }
    };

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hOutRead = nullptr, hOutWrite = nullptr;
    HANDLE hErrRead = nullptr, hErrWrite = nullptr;
    if (!CreatePipe(&hOutRead, &hOutWrite, &sa, 0)) {
        running_.store(false);
        cleanupTemp();
        result.errorOutput = L"İletişim borusu (stdout pipe) oluşturulamadı.";
        return result;
    }
    if (!CreatePipe(&hErrRead, &hErrWrite, &sa, 0)) {
        CloseHandle(hOutRead);
        CloseHandle(hOutWrite);
        running_.store(false);
        cleanupTemp();
        result.errorOutput = L"İletişim borusu (stderr pipe) oluşturulamadı.";
        return result;
    }

    SetHandleInformation(hOutRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hErrRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hNul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    // Create Job Object so child ffmpeg.exe is ALWAYS terminated if cancelled or parent exits
    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = (hNul != INVALID_HANDLE_VALUE) ? hNul : nullptr;
    si.hStdOutput = hOutWrite;
    si.hStdError = hErrWrite;

    std::wstring cmdLine = BuildCommandLine(ffmpegPath, cmd.args);
    if (onLog) {
        onLog(L"Komut: " + cmdLine);
    }

    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    std::wstring workDir = std::filesystem::path(ffmpegPath).parent_path().wstring();

    PROCESS_INFORMATION pi{};
    BOOL created = CreateProcessW(
        ffmpegPath.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si,
        &pi);

    CloseHandle(hOutWrite);
    CloseHandle(hErrWrite);
    if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);

    if (!created) {
        CloseHandle(hOutRead);
        CloseHandle(hErrRead);
        if (hJob) CloseHandle(hJob);
        running_.store(false);
        cleanupTemp();
        result.errorOutput = L"ffmpeg.exe başlatılamadı. Yol: " + ffmpegPath;
        return result;
    }

    if (hJob) {
        AssignProcessToJobObject(hJob, pi.hProcess);
    }
    {
        std::lock_guard<std::mutex> lk(handleMutex_);
        hJob_ = hJob;
        hProcess_ = pi.hProcess;
    }

    ResumeThread(pi.hThread);

    // Concurrently drain stderr to prevent pipe buffer deadlock
    std::string stderrBuf;
    std::thread errThread([&]() {
        char buf[4096];
        DWORD readBytes = 0;
        std::string pendingLine;
        while (ReadFile(hErrRead, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0) {
            stderrBuf.append(buf, readBytes);
            pendingLine.append(buf, readBytes);
            size_t pos = 0;
            while ((pos = pendingLine.find('\n')) != std::string::npos) {
                std::string line = TrimAscii(pendingLine.substr(0, pos));
                pendingLine.erase(0, pos + 1);
                if (!line.empty() && onLog) {
                    onLog(L"[FFmpeg] " + Utf8ToWide(line));
                }
            }
        }
        std::string tail = TrimAscii(pendingLine);
        if (!tail.empty() && onLog) {
            onLog(L"[FFmpeg] " + Utf8ToWide(tail));
        }
    });

    // Parse -progress pipe:1 key=value lines on current thread
    std::string pendingOut;
    char outChunk[2048];
    DWORD outRead = 0;
    ProgressPayload prog;
    prog.totalSec = cmd.expectedDurationSec;

    auto lastNotify = std::chrono::steady_clock::now() - std::chrono::milliseconds(200);

    while (ReadFile(hOutRead, outChunk, sizeof(outChunk), &outRead, nullptr) && outRead > 0) {
        pendingOut.append(outChunk, outRead);
        size_t pos = 0;
        while ((pos = pendingOut.find('\n')) != std::string::npos) {
            std::string line = TrimAscii(pendingOut.substr(0, pos));
            pendingOut.erase(0, pos + 1);
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;

            std::string key = line.substr(0, eq);
            std::string val = TrimAscii(line.substr(eq + 1));

            if (key == "out_time_us" || key == "out_time_ms") {
                // Note: FFmpeg's out_time_ms is ALSO in microseconds in most builds!
                try {
                    int64_t us = std::stoll(val);
                    if (us >= 0) {
                        prog.outTimeSec = static_cast<double>(us) / 1000000.0;
                    }
                } catch (...) {}
            } else if (key == "speed") {
                prog.speed = Utf8ToWide(val);
            } else if (key == "progress") {
                auto now = std::chrono::steady_clock::now();
                prog.elapsedSec = std::chrono::duration<double>(now - startTime).count();
                if (val == "end") {
                    prog.percent = 100.0;
                    if (onProgress) onProgress(prog);
                } else {
                    if (prog.totalSec > 0.05) {
                        prog.percent = std::clamp((prog.outTimeSec / prog.totalSec) * 100.0, 0.0, 99.5);
                    }
                    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastNotify).count() >= 80) {
                        lastNotify = now;
                        if (onProgress) onProgress(prog);
                    }
                }
            }
        }
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);

    if (errThread.joinable()) errThread.join();

    {
        std::lock_guard<std::mutex> lk(handleMutex_);
        hJob_ = nullptr;
        hProcess_ = nullptr;
    }

    CloseHandle(hOutRead);
    CloseHandle(hErrRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (hJob) CloseHandle(hJob);

    cleanupTemp();
    running_.store(false);

    result.elapsedSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
    result.cancelled = cancelled_.load();
    result.exitCode = static_cast<int>(exitCode);
    result.success = (!result.cancelled && exitCode == 0);
    result.errorOutput = Utf8ToWide(TrimAscii(stderrBuf));
    return result;
}

} // namespace videox
