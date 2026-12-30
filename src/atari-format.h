// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstddef>
#include <cstdint>

namespace atari {
inline constexpr uint32_t rate = 44100;
inline constexpr int channels = 2, bitsPerSample = 16, bytesPerFrame = 4;
inline constexpr int defaultLoops = 1, minLoops = 1, maxLoops = 10;
inline constexpr int defaultAutoFadeSeconds = 10, maxAutoFadeSeconds = 600;
inline constexpr int fadeSeconds = 5;
enum class LoopPolicy { Automatic, ForceOn, ForceOff };
enum class FadeReason { None, ExplicitLoop, DetectedLoop, OverrideOn, OverrideOff, BelowThreshold, Uncertain };
inline constexpr int defaultDurationSeconds = 180, maxDurationMs = 30 * 60 * 1000;
inline constexpr size_t maxFileSize = 32u * 1024 * 1024;
}
