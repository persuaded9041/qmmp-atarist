// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
class AtariAudioRenderer;
namespace atari {
// A conservative audio-recurrence test, not a declaration of musical intent.
bool detectsLoop(AtariAudioRenderer &renderer, int subsong, uint64_t baseSamples);
}
