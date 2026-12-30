// SPDX-License-Identifier: GPL-2.0-only
#include "atari-format.h"
#include "AtariAudio.h"
#include "loop-detector.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include <filesystem>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <sys/resource.h>
#endif

namespace {
using namespace atari;
using Renderer = std::unique_ptr<AtariAudioRenderer, decltype(&AtariAudioRenderer::Destroy)>;

uint32_t be32(const uint8_t *p)
{
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

bool readFile(const char *path, std::vector<uint8_t> &data)
{
    std::ifstream input(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 17 || size > std::streamoff(maxFileSize)) return false;
    data.resize(size_t(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char *>(data.data()), std::streamsize(size))) return false;
    // Bound the declared unpacked sizes before the library allocates memory.
    const auto *p = data.data();
    if (!std::memcmp(p + 2, "-lh5-", 5)) {
        if (data.size() < 22 || p[20] != 0) return false;
        const auto n = uint32_t(p[11]) | uint32_t(p[12]) << 8 |
                       uint32_t(p[13]) << 16 | uint32_t(p[14]) << 24;
        if (n < 17 || n > maxFileSize) return false;
    }
    if (!std::memcmp(p, "ICE!", 4) || !std::memcmp(p, "Ice!", 4)) {
        if (be32(p + 8) < 17 || be32(p + 8) > maxFileSize ||
            be32(p + 4) > data.size()) return false;
    }
    return true;
}

struct Plan {
    uint64_t base = 0, loop = 0, end = 0, fade = 0;
    bool estimated = false;
    FadeReason reason = FadeReason::None;
};

uint64_t explicitLoop(const AtariAudioRenderer::SongInfo &info, uint64_t base)
{
    if (info.fileType != AtariAudioRenderer::eFileType::eYm) return 0;
    const auto *raw = static_cast<const uint8_t *>(info.rawBinaryData);
    const auto size = info.rawBinaryDataSize;
    uint32_t frames = 0, start = 0;
    if (size >= 34 && (!std::memcmp(raw, "YM5!", 4) || !std::memcmp(raw, "YM6!", 4))) {
        frames = be32(raw + 12);
        start = be32(raw + 28);
    } else if (size >= 22 && !std::memcmp(raw, "YM3b", 4) && (size-8)%14 == 0) {
        frames = (size-8)/14;
        const auto *p = raw+size-4;
        start = uint32_t(p[0]) | uint32_t(p[1]) << 8 |
                uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    }
    // Zero is ambiguous in historical YM files; only nonzero valid points
    // are treated as explicit loop declarations.
    return start > 0 && start < frames && frames && base % frames == 0
        ? base/frames*(frames-start) : 0;
}

Plan plan(AtariAudioRenderer &renderer, int sub, int loops, int threshold, LoopPolicy policy)
{
    Plan p;
    const auto &info = renderer.GetSongInfo();
    p.base = renderer.GetSubsongDurationSample(sub);
    if (!p.base) {
        if (info.fileType != AtariAudioRenderer::eFileType::eSndh) return {};
        p.base = defaultDurationSeconds * uint64_t(rate);
        p.estimated = true;
    }
    if (p.base > uint64_t(maxDurationMs)*rate/1000) return {};
    p.loop = explicitLoop(info, p.base);
    bool fade = false;
    if (policy == LoopPolicy::ForceOff) {
        p.loop = 0;
        p.reason = FadeReason::OverrideOff;
    } else if (policy == LoopPolicy::ForceOn) {
        fade = true;
        p.reason = FadeReason::OverrideOn;
    } else if (p.loop) {
        fade = true;
        p.reason = FadeReason::ExplicitLoop;
    } else if (p.estimated) {
        p.reason = FadeReason::Uncertain;
    } else if (p.base < uint64_t(threshold)*rate) {
        p.reason = FadeReason::BelowThreshold;
    } else if (detectsLoop(renderer, sub, p.base)) {
        fade = true;
        p.reason = FadeReason::DetectedLoop;
    } else {
        p.reason = FadeReason::Uncertain;
    }
    // The existing loop-count option only applies to an explicit YM loop.
    // For detected/forced SNDH loops, continue the live driver for five seconds.
    p.end = p.base + p.loop * (loops - 1);
    if (fade) {
        p.fade = p.end;
        p.end += fadeSeconds * rate;
    }
    if (p.end > uint64_t(maxDurationMs)*rate/1000) return {};
    return p;
}

void field(const char *value)
{
    if (value) std::fwrite(value, 1, std::strlen(value), stdout);
    std::fputc(0, stdout);
}

int mainImpl(int argc, char **argv)
{
    if (argc != 5 && argc != 7) return 2;
    const std::string mode(argv[1]);
    if (mode != "info" && mode != "play") return 2;
    char *end = nullptr;
    long sub = std::strtol(argv[3], &end, 10);
    if (*end || sub < 0 || sub > 128) return 2;
    const long loops = std::strtol(argv[4], &end, 10);
    if (*end || loops < minLoops || loops > maxLoops) return 2;
    int threshold = defaultAutoFadeSeconds;
    LoopPolicy policy = LoopPolicy::Automatic;
    if (argc == 7) {
        const long value = std::strtol(argv[5], &end, 10);
        if (*end || value < 0 || value > maxAutoFadeSeconds) return 2;
        threshold = int(value);
        const std::string option(argv[6]);
        if (option == "on") policy = LoopPolicy::ForceOn;
        else if (option == "off") policy = LoopPolicy::ForceOff;
        else if (option != "auto") return 2;
    }
    std::vector<uint8_t> data;
    if (!readFile(argv[2], data)) return 3;
    Renderer r(AtariAudioRenderer::Create(data.data(), uint32_t(data.size()), rate),
               AtariAudioRenderer::Destroy);
    if (!r) return 4;
    const auto &info = r->GetSongInfo();
    if (info.subsongCount < 1 || info.subsongCount > 128) return 4;
    if (!sub) sub = info.defaultSubsong;
    if (sub < 1 || sub > info.subsongCount) return 4;
    const auto p = plan(*r, int(sub), int(loops), threshold, policy);
    if (!p.end) return 4;
    if (mode == "info") {
        std::printf("%llu\n%llu\n%d\n%ld\n%d\n%d\n%u\n%d\n%d\n%d\n",
                    (unsigned long long)(p.end * 1000 / rate),
                    (unsigned long long)(p.loop * 1000 / rate), info.subsongCount, sub,
                    info.playerTickRate, p.estimated ? 1 : 0, info.ym2149Clock, int(rate), p.fade ? 1 : 0, int(p.reason));
        field(info.musicName); field(info.musicAuthor); field(info.year);
        field(info.ripper); field(info.converter); field(info.fileFormat);
        // AtariAudio exposes YM's third string as converter; the YM format calls it comment.
        return std::ferror(stdout) ? 5 : 0;
    }
    if (!r->InitSubSong(int(sub), true)) return 4;
    constexpr uint32_t block = 2048;
    std::array<int16_t, block> mono{};
    std::array<uint8_t, block * bytesPerFrame> pcm{};
    for (uint64_t pos = 0; pos < p.end;) {
        const auto count = uint32_t(std::min<uint64_t>(block, p.end - pos));
        mono.fill(0);
        r->AudioRender(mono.data(), count);
        for (uint32_t i = 0; i < count; ++i) {
            int32_t sample = mono[i];
            if (p.fade && pos + i >= p.fade)
                sample = int32_t(int64_t(sample) * int64_t(p.end - pos - i - 1) /
                                 int64_t(p.end - p.fade - 1));
            const auto v = uint16_t(sample);
            pcm[i*4] = pcm[i*4+2] = uint8_t(v);
            pcm[i*4+1] = pcm[i*4+3] = uint8_t(v >> 8);
        }
        if (std::fwrite(pcm.data(), bytesPerFrame, count, stdout) != count ||
            std::fflush(stdout) != 0) return 5;
        pos += count;
    }
    return 0;
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
{
    if (_setmode(_fileno(stdout), _O_BINARY) < 0) return 5;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    // Apply renderer limits where nested jobs are supported.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_PROCESS_TIME;
        limit.BasicLimitInformation.PerProcessUserTimeLimit.QuadPart = 180LL * 10000000;
        limit.ProcessMemoryLimit = 512u * 1024 * 1024;
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof limit))
            AssignProcessToJobObject(job, GetCurrentProcess());
    }
    int result = 6;
    try {
        std::vector<std::string> arguments;
        std::vector<char *> pointers;
        for (int i = 0; i < argc; ++i) {
            const auto utf8 = std::filesystem::path(argv[i]).u8string();
            arguments.emplace_back(reinterpret_cast<const char *>(utf8.data()), utf8.size());
        }
        for (auto &arg : arguments) pointers.push_back(arg.data());
        pointers.push_back(nullptr);
        result = mainImpl(argc, pointers.data());
    } catch (...) {}
    if (job) CloseHandle(job);
    return result;
}
#else
int main(int argc, char **argv)
{
    // Keep malformed input or a broken emulated driver out of the player process.
    const rlimit core{0, 0}, memory{512u*1024*1024, 512u*1024*1024}, cpu{180, 180};
    setrlimit(RLIMIT_CORE, &core);
    setrlimit(RLIMIT_AS, &memory);
    setrlimit(RLIMIT_CPU, &cpu);
    try { return mainImpl(argc, argv); }
    catch (...) { return 6; }
}
#endif
