// STEMS mask overview (module 22c): what the mask preview strip draws, one value per frame and
// stem, made once per cache on the STEMS worker. Phase 4: "a strip shows 4 colourless bands
// so you can see where vocals, bass, drums and other sit in time". Contracts tested here:
//   - one value per frame and stem; a frame whose audio was silent is blank in every lane
//     (the separator calls silence "other", which would light that lane up)
//   - a lane follows its stem in time
//   - each octave from 40 Hz to 16 kHz counts the same (a plain mean over bins would be
//     nearly all treble); bins outside that range do not count
//   - each lane is scaled to its own loudest frame, but never by more than 8 times, so a stem
//     that is barely there does not fill its lane
//   - an empty cache gives an empty overview
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <vector>

#include "dsp/stems/MaskCache.h"
#include "dsp/stems/Overview.h"

using namespace strat3::dsp;

namespace {

constexpr double kFs = 48000.0;

double binHz (int k) { return k * kFs / kMaskFft; }

/** `frames` frames; stemAt (frame, bin) names the stem holding the whole bin. Every print is
 *  loud (-20 dB) unless the test silences it. */
MaskCache cacheOf (int frames, const std::function<int (int, int)>& stemAt)
{
    MaskCache c;
    c.sampleRate = kFs;
    c.startSample = 0;
    c.frames = frames;
    c.masks.assign (static_cast<std::size_t> (frames) * kStems * kMaskBins, 0);
    for (int f = 0; f < frames; ++f)
        for (int k = 0; k < kMaskBins; ++k)
            c.masks[maskIndex (f, stemAt (f, k), k)] = kMaskFull;
    c.prints.assign (static_cast<std::size_t> (frames + 1), BlockPrint { {}, -20 });
    return c;
}

} // namespace

TEST_CASE ("stems overview: one value per frame and stem; silent frames are blank", "[dsp][stems][overview]")
{
    auto c = cacheOf (40, [] (int, int) { return kStemOth; });
    // Frame f covers prints f and f + 1: silencing prints 10..20 silences frames 10..19.
    for (int p = 10; p <= 20; ++p)
        c.prints[static_cast<std::size_t> (p)].levelDb = -128;
    const auto o = overview (c);
    REQUIRE (o.size() == 40u);
    for (int f = 0; f < 40; ++f)
    {
        INFO ("frame " << f);
        const bool silent = f >= 10 && f <= 19;
        CHECK (static_cast<int> (o[static_cast<std::size_t> (f)][kStemOth]) == (silent ? 0 : kMaskFull));
        CHECK (o[static_cast<std::size_t> (f)][kStemVoc] == 0);
    }

    // Prints past the end of the list count as silent (a cache cut short at its last print).
    c.prints.resize (35);   // frame 34 has print 34 only, and it is loud
    c.prints[34].levelDb = -128;
    const auto cut = overview (c);
    CHECK (cut[33][kStemOth] == kMaskFull);   // prints 33 and 34: one loud is enough
    CHECK (cut[34][kStemOth] == 0);
    CHECK (cut[39][kStemOth] == 0);

    // A lane's scale comes from frames with sound: "other" holding all of a silent frame (as
    // the separator makes it) does not dim the half it holds where the music plays.
    auto half = cacheOf (4, [] (int f, int k) { return f < 2 && k % 2 == 0 ? kStemVoc : kStemOth; });
    half.prints[2].levelDb = half.prints[3].levelDb = half.prints[4].levelDb = -128;   // frames 2, 3
    const auto h = overview (half);
    REQUIRE (h.size() == 4u);
    CHECK (h[0][kStemOth] == kMaskFull);
    CHECK (h[1][kStemOth] == kMaskFull);
    CHECK (h[2][kStemOth] == 0);
}

TEST_CASE ("stems overview: a lane follows its stem in time", "[dsp][stems][overview]")
{
    const auto c = cacheOf (100, [] (int f, int) { return f < 50 ? kStemBass : kStemDrm; });
    const auto o = overview (c);
    REQUIRE (o.size() == 100u);
    for (int f : { 0, 25, 49 })
    {
        CHECK (o[static_cast<std::size_t> (f)][kStemBass] == kMaskFull);
        CHECK (o[static_cast<std::size_t> (f)][kStemDrm] == 0);
    }
    for (int f : { 50, 75, 99 })
    {
        CHECK (o[static_cast<std::size_t> (f)][kStemBass] == 0);
        CHECK (o[static_cast<std::size_t> (f)][kStemDrm] == kMaskFull);
    }
    for (const auto& v : o)
        CHECK ((v[kStemVoc] == 0 && v[kStemOth] == 0));   // never present: stays dark
}

TEST_CASE ("stems overview: each octave from 40 Hz to 16 kHz counts the same", "[dsp][stems][overview]")
{
    // Frame 0: vocals in 500..1000 Hz; frame 1: vocals in 4..8 kHz; frame 2: vocals only
    // above 16 kHz and below 40 Hz; frame 3: vocals everywhere (the lane's loudest).
    const auto inBand = [] (int k, double lo, double hi) { return binHz (k) >= lo && binHz (k) < hi; };
    const auto c = cacheOf (4, [&] (int f, int k) -> int
    {
        switch (f)
        {
            case 0: return inBand (k, 500.0, 1000.0) ? kStemVoc : kStemOth;
            case 1: return inBand (k, 4000.0, 8000.0) ? kStemVoc : kStemOth;
            case 2: return inBand (k, 16000.0, 1.0e9) || inBand (k, 0.0, 40.0) ? kStemVoc : kStemOth;
            default: return static_cast<int> (kStemVoc);
        }
    });
    const auto o = overview (c);
    REQUIRE (o.size() == 4u);
    const int low = o[0][kStemVoc], high = o[1][kStemVoc];
    INFO ("500-1000 Hz " << low << ", 4-8 kHz " << high);
    // 40 Hz .. 16 kHz is 8.6 octaves: one octave is about 255 / 8.6 = 30 of the lane.
    CHECK (std::abs (low - high) <= 3);
    CHECK (std::abs (low - 30) <= 4);
    CHECK (o[2][kStemVoc] == 0);
    CHECK (o[3][kStemVoc] == kMaskFull);
}

TEST_CASE ("stems overview: a lane is scaled to its loudest frame, at most 8 times", "[dsp][stems][overview]")
{
    // Vocals hold 16 / 255 of every bin in every frame (1/16 of the spectrum): scaled 8 times,
    // the lane shows half. Bass holds half of every bin in frame 0 and a quarter in frame 1:
    // scaled 2 times, full then half.
    MaskCache c = cacheOf (2, [] (int, int) { return kStemOth; });
    for (int f = 0; f < 2; ++f)
        for (int k = 0; k < kMaskBins; ++k)
        {
            const int voc = 16, bass = f == 0 ? 128 : 64;
            c.masks[maskIndex (f, kStemVoc, k)] = static_cast<std::uint8_t> (voc);
            c.masks[maskIndex (f, kStemBass, k)] = static_cast<std::uint8_t> (bass);
            c.masks[maskIndex (f, kStemOth, k)] = static_cast<std::uint8_t> (kMaskFull - voc - bass);
        }
    const auto o = overview (c);
    REQUIRE (o.size() == 2u);
    CHECK (std::abs (static_cast<int> (o[0][kStemVoc]) - 128) <= 1);
    CHECK (std::abs (static_cast<int> (o[1][kStemVoc]) - 128) <= 1);
    CHECK (o[0][kStemBass] == kMaskFull);
    CHECK (std::abs (static_cast<int> (o[1][kStemBass]) - 128) <= 1);

    // Rounded to the nearest step: drums 200 then 90 of 255 scale to 255 and 114.75 -> 115.
    for (int f = 0; f < 2; ++f)
        for (int k = 0; k < kMaskBins; ++k)
        {
            const int drm = f == 0 ? 200 : 90;
            c.masks[maskIndex (f, kStemVoc, k)] = 0;
            c.masks[maskIndex (f, kStemBass, k)] = 0;
            c.masks[maskIndex (f, kStemDrm, k)] = static_cast<std::uint8_t> (drm);
            c.masks[maskIndex (f, kStemOth, k)] = static_cast<std::uint8_t> (kMaskFull - drm);
        }
    const auto d = overview (c);
    CHECK (d[0][kStemDrm] == kMaskFull);
    CHECK (d[1][kStemDrm] == 115);
}

TEST_CASE ("stems overview: an empty cache gives an empty overview", "[dsp][stems][overview]")
{
    CHECK (overview (MaskCache {}).empty());
    MaskCache noRate = cacheOf (3, [] (int, int) { return kStemOth; });
    noRate.sampleRate = 0.0;   // no rate: no frequency weighting is possible
    CHECK (overview (noRate).empty());
    MaskCache shortMasks = cacheOf (3, [] (int, int) { return kStemOth; });
    shortMasks.masks.pop_back();   // claims more frames than it holds: never read past the end
    CHECK (overview (shortMasks).empty());
}
