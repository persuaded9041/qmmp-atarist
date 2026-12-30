// SPDX-License-Identifier: GPL-2.0-only
#include "loop-detector.h"
#include "atari-format.h"
#include "AtariAudioRenderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

namespace atari {
namespace {
constexpr int fftSize = 1024;
constexpr int bandCount = 32;
constexpr double minimumScore = 0.90;
constexpr double minimumTemporalScore = 0.80;
constexpr double minimumTemporalVariation = 0.08;
constexpr auto analysisBudget = std::chrono::milliseconds(3500);
using Feature = std::array<float, bandCount>;
using Clock = std::chrono::steady_clock;

class Spectrum {
public:
    explicit Spectrum(unsigned hop) : m_hop(hop)
    {
        for (int i = 0; i < fftSize; ++i) {
            unsigned v = unsigned(i), reversed = 0;
            for (int k = 0; k < 10; ++k) {
                reversed = (reversed << 1) | (v & 1);
                v >>= 1;
            }
            m_reverse[i] = reversed;
        }
        for (int i = 0; i < fftSize / 2; ++i) {
            const double a = -2 * std::numbers::pi * i / fftSize;
            m_twiddle[i] = {float(std::cos(a)), float(std::sin(a))};
        }
        for (unsigned i = 0; i < hop; ++i)
            m_window[i] = float(0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / (hop - 1)));
        for (int i = 0; i <= bandCount; ++i)
            m_edges[i] = int(std::round(2 * std::pow(224.0, double(i)/bandCount)));
        for (int i = 1; i <= bandCount; ++i)
            m_edges[i] = std::max(m_edges[i], m_edges[i-1]+1);
    }

    Feature operator()(const std::vector<int16_t> &previous, const std::vector<int16_t> &next)
    {
        m_values.fill({});
        // Two adjacent frames, downsampled by two with a two-sample average.
        // This keeps the FFT small and the time alignment at the replay tick.
        const auto read = [&](unsigned i) {
            return i < m_hop ? previous[i] : next[i-m_hop];
        };
        for (unsigned i = 0; i < m_hop; ++i)
            m_values[m_reverse[i]] = (float(read(i*2)) + float(read(i*2+1))) *
                                      (0.5f * m_window[i]);
        for (int len = 2; len <= fftSize; len *= 2) {
            const int half = len/2, step = fftSize/len;
            for (int i = 0; i < fftSize; i += len)
                for (int j = 0; j < half; ++j) {
                    const auto x = m_values[i+j], y = m_values[i+j+half]*m_twiddle[j*step];
                    m_values[i+j] = x+y;
                    m_values[i+j+half] = x-y;
                }
        }
        Feature out{};
        std::array<double, bandCount> powers{};
        double peak = 0;
        for (int j = 0; j < bandCount; ++j) {
            for (int k = m_edges[j]; k < m_edges[j+1]; ++k)
                powers[j] += std::norm(m_values[k]);
            peak = std::max(peak, powers[j]);
        }
        // Ignore low-energy leakage caused by the different oscillator phase
        // at the loop point. Preserve the audible spectral shape instead.
        for (int j = 0; j < bandCount; ++j)
            out[j] = float(std::log1p(std::max(powers[j], peak*0.0001)));
        return out;
    }

private:
    unsigned m_hop;
    std::array<unsigned, fftSize> m_reverse{};
    std::array<std::complex<float>, fftSize/2> m_twiddle{};
    std::array<std::complex<float>, fftSize> m_values{};
    std::array<float, fftSize> m_window{};
    std::array<int, bandCount+1> m_edges{};
};

double energy(const Feature &a)
{
    double sum = 0;
    for (float v : a) sum += double(v)*v;
    return sum;
}

double dot(const Feature &a, const Feature &b)
{
    double sum = 0;
    for (int j = 0; j < bandCount; ++j) sum += double(a[j])*b[j];
    return sum;
}

bool resemblesEarlierAudio(std::vector<Feature> &features, size_t history, size_t count,
                           Clock::time_point deadline)
{
    // Normalize each band across the analysis, so both tone and noise changes
    // are represented without letting a handful of loud bins dominate.
    for (int j = 0; j < bandCount; ++j) {
        double mean = 0, sq = 0;
        for (const auto &f : features) { mean += f[j]; sq += double(f[j])*f[j]; }
        mean /= features.size();
        const double dev = std::sqrt(std::max(0.0, sq/features.size()-mean*mean));
        const double scale = std::max(0.15, dev);
        for (auto &f : features) f[j] = float((f[j]-mean)/scale);
    }
    const size_t query = history+1;
    Feature qMean{};
    double qNorm = 0;
    for (size_t j = 0; j < count; ++j) {
        qNorm += energy(features[query+j]);
        for (int k = 0; k < bandCount; ++k) qMean[k] += features[query+j][k]/float(count);
    }
    const double qVar = std::max(0.0, qNorm - count*energy(qMean));
    if (qVar < minimumTemporalVariation * count * bandCount) return false;

    std::vector<double> prefix(history+1);
    for (size_t i = 0; i < history; ++i)
        prefix[i+1] = prefix[i]+energy(features[i]);
    double best = -1;
    size_t bestStart = 0;
    for (size_t i = 0; i+count <= history; ++i) {
        if ((i & 63) == 0 && Clock::now() >= deadline) return false;
        const double norm = prefix[i+count]-prefix[i];
        if (norm < 1e-8) continue;
        double product = 0;
        for (size_t j = 0; j < count; ++j)
            product += dot(features[i+j], features[query+j]);
        const double score = product/std::sqrt(norm*qNorm);
        if (score > best) { best = score; bestStart = i; }
    }
    if (best < minimumScore) return false;

    Feature mean{};
    for (size_t j = 0; j < count; ++j)
        for (int k = 0; k < bandCount; ++k) mean[k] += features[bestStart+j][k]/float(count);
    const double matchNorm = prefix[bestStart+count]-prefix[bestStart];
    const double matchVar = std::max(0.0, matchNorm-count*energy(mean));
    if (matchVar < minimumTemporalVariation * count * bandCount) return false;
    const double centered = best*std::sqrt(matchNorm*qNorm)-count*dot(mean,qMean);
    return centered/std::sqrt(matchVar*qVar) >= minimumTemporalScore;
}
}

bool detectsLoop(AtariAudioRenderer &renderer, int subsong, uint64_t baseSamples)
{
    const auto deadline = Clock::now()+analysisBudget;
    // Use the driver's native replay-tick length, grouping high-frequency
    // ticks into roughly 20 ms frames. Align the frames to the declared end.
    const auto tickRate = renderer.GetSongInfo().playerTickRate;
    unsigned hop = rate/50;
    if (tickRate > 0 && tickRate <= 10000) {
        const auto tickSamples = uint64_t(rate)*313*512*50 /
                                 (uint64_t(tickRate)*AtariAudioRenderer::kAtariSTECpuClock);
        const auto grouped = tickSamples * std::max(1, (tickRate+25)/50);
        if (grouped >= 600 && grouped <= fftSize) hop = unsigned(grouped);
    }
    const auto history = size_t(baseSamples/hop);
    // Extremely short effects do not provide enough material for reliable
    // recurrence detection. They can still be explicitly overridden.
    if (history < 31 || baseSamples > uint64_t(maxDurationMs)*rate/1000) return false;
    const size_t count = std::min(history-1, size_t(rate*5/2/hop));
    if (count < 30 || !renderer.InitSubSong(subsong, true)) return false;
    const auto offset = uint32_t(baseSamples % hop);
    if (offset) renderer.FastForward(offset);
    Spectrum spectrum(hop);
    std::vector<int16_t> previous(hop), current(hop);
    std::vector<Feature> features;
    features.reserve(history+count+1);
    renderer.AudioRender(previous.data(), hop);
    double tailEnergy = 0;
    double tailDiffEnergy = 0;
    for (size_t i = 0; i < history+count+1; ++i) {
        if ((i & 15) == 0 && Clock::now() >= deadline) return false;
        std::fill(current.begin(), current.end(), 0);
        renderer.AudioRender(current.data(), hop);
        if (i >= history) {
            for (size_t j = 0; j < current.size(); ++j) {
                tailEnergy += double(current[j])*current[j];
                if (j) {
                    const double diff = double(current[j])-current[j-1];
                    tailDiffEnergy += diff*diff;
                }
            }
        }
        features.push_back(spectrum(previous, current));
        previous.swap(current);
    }
    // Silence, DC and a driver that simply stops must never produce a fade.
    if (tailEnergy < 100.0*100.0*hop*(count+1) ||
        tailDiffEnergy < 10.0*10.0*hop*(count+1)) return false;
    return resemblesEarlierAudio(features, history, count, deadline);
}
}
