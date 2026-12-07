#pragma once
// STEMS mask overview (module 22c): what the mask preview strip draws, one value per frame and
// stem (0 = none of the spectrum, 255 = the lane's full height). Built once per cache, on the
// STEMS worker: allocates, never on the audio thread.
//
// A frame's value for a stem is its mean mask over 40 Hz .. 16 kHz, each bin weighted by the
// octaves it spans (the integral of df / f over the bin), so each octave counts the same: a
// plain mean over bins would be almost all treble, where nobody looks for vocals or bass.
// Each lane is then scaled to its own loudest frame, but by at most 8 times, so a stem that is
// barely there stays dim instead of filling its lane [INFERRED own tuning].
// A frame whose two prints are both silent is blank in every lane: the separator calls silence
// "other", and a lit lane over silence would read as music.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "dsp/stems/Fingerprint.h"
#include "dsp/stems/MaskCache.h"

namespace strat3::dsp {

using StemPresence = std::array<std::uint8_t, kStems>;

inline constexpr double kOverviewLoHz = 40.0, kOverviewHiHz = 16000.0;
inline constexpr float kOverviewMaxScale = 8.0f;

/** Per-bin weights (summing to 1) for the overview mean at `sampleRate`. Empty if no bin of
 *  the rate reaches into 40 Hz .. 16 kHz. */
inline std::vector<float> overviewWeights (double sampleRate)
{
    std::vector<float> w (static_cast<std::size_t> (kMaskBins), 0.0f);
    const double binHz = sampleRate / kMaskFft;
    double sum = 0.0;
    for (int k = 0; k < kMaskBins; ++k)
    {
        const double lo = std::max ((k - 0.5) * binHz, kOverviewLoHz);
        const double hi = std::min ((k + 0.5) * binHz, kOverviewHiHz);
        if (hi > lo)
        {
            const double octaves = std::log (hi / lo);
            w[static_cast<std::size_t> (k)] = static_cast<float> (octaves);
            sum += octaves;
        }
    }
    if (sum <= 0.0)
        return {};
    for (auto& x : w)
        x = static_cast<float> (static_cast<double> (x) / sum);
    return w;
}

/** One StemPresence per frame of `c`. Empty for an empty or malformed cache, or no rate. */
inline std::vector<StemPresence> overview (const MaskCache& c)
{
    const auto frames = static_cast<std::size_t> (std::max (0, c.frames));
    if (frames == 0 || c.masks.size() < frames * kStems * kMaskBins)
        return {};
    const auto w = overviewWeights (c.sampleRate);   // empty for a rate of 0 (or NaN)
    if (w.empty())
        return {};

    // A missing print (a cache cut short) counts as silent.
    const auto silentPrint = [&c] (std::size_t p) { return p >= c.prints.size() || isSilent (c.prints[p]); };

    std::vector<std::array<float, kStems>> mean (frames);
    std::vector<bool> silent (frames);
    std::array<float, kStems> laneMax {};
    for (std::size_t f = 0; f < frames; ++f)
    {
        silent[f] = silentPrint (f) && silentPrint (f + 1);
        for (int s = 0; s < kStems; ++s)
        {
            const std::uint8_t* m = &c.masks[maskIndex (static_cast<int> (f), s, 0)];
            float acc = 0.0f;
            for (std::size_t k = 0; k < static_cast<std::size_t> (kMaskBins); ++k)
                acc += w[k] * static_cast<float> (m[k]);
            const float v = acc * (1.0f / static_cast<float> (kMaskFull));
            mean[f][static_cast<std::size_t> (s)] = v;
            if (! silent[f])
                laneMax[static_cast<std::size_t> (s)] = std::max (laneMax[static_cast<std::size_t> (s)], v);
        }
    }

    std::vector<StemPresence> out (frames, StemPresence {});
    for (int s = 0; s < kStems; ++s)
    {
        const auto si = static_cast<std::size_t> (s);
        const float scale = 1.0f / std::max (laneMax[si], 1.0f / kOverviewMaxScale);
        for (std::size_t f = 0; f < frames; ++f)
            if (! silent[f])
                out[f][si] = static_cast<std::uint8_t> (std::lround (std::min (1.0f, mean[f][si] * scale) * kMaskFull));
    }
    return out;
}

} // namespace strat3::dsp
