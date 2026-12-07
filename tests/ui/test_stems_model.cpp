// STEMS in the native editor (module 22c): the pure logic under the STEMS row and its editor.
// Phase 4: one STEMS layer that expands into 4 sub-rows; a mask preview strip of 4 colourless
// bands over time; "STEMS STALE" when the audio no longer matches; the delivery bar carries the
// cache state ("STEM MASKS: CACHED 0:00-3:42"). Phase 5: STEMS runs in MIX and MASTER only.
// Contracts tested here:
//   - the status the row, the delivery bar and the editor show for every phase of the session,
//     the layer's own state (stale) and the latency mode (TRACK has no STEMS)
//   - which of ANALYSE / CANCEL the button offers
//   - clock text, the overview resampled to pixel columns, the playhead's x
//   - stem names, parameter ids and accessibility labels
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "ui/model/StemsModel.h"

using namespace strat3::ui;
namespace engine = strat3::engine;
namespace dsp = strat3::dsp;
namespace processor = strat3::processor;
using Catch::Matchers::WithinAbs;
using processor::StemsPhase;

namespace {

constexpr double kFs = 48000.0;

processor::StemsInfo infoIn (StemsPhase phase)
{
    processor::StemsInfo i;
    i.phase = phase;
    i.budgetSeconds = 699.05;
    if (phase == StemsPhase::Ready)
    {
        i.cacheSampleRate = kFs;
        i.cacheStartSeconds = 0.0;
        i.cacheEndSeconds = 222.4;
    }
    return i;
}

StemsView viewOf (const processor::StemsInfo& i, dsp::StemsStatus layer = dsp::StemsStatus::Active,
                  engine::LatencyMode mode = engine::LatencyMode::Mix)
{
    return stemsView (i, layer, mode, kFs);
}

bool has (const std::string& text, const std::string& part) { return text.find (part) != std::string::npos; }

} // namespace

TEST_CASE ("stems clock: minutes and seconds, to the nearest second", "[ui][stems]")
{
    CHECK (formatClock (0.0) == "0:00");
    CHECK (formatClock (59.4) == "0:59");
    CHECK (formatClock (59.6) == "1:00");   // a 2 s pass ends at 1.995 s: it reads 0:02
    CHECK (formatClock (61.0) == "1:01");
    CHECK (formatClock (222.4) == "3:42");
    CHECK (formatClock (3725.0) == "62:05");
    CHECK (formatClock (-3.0) == "0:00");
    CHECK (formatClock (std::numeric_limits<double>::quiet_NaN()) == "--:--");
}

TEST_CASE ("stems view: before any analysis, ANALYSE is offered", "[ui][stems]")
{
    const auto v = viewOf (infoIn (StemsPhase::Idle), dsp::StemsStatus::NoCache);
    CHECK (v.row == "NOT ANALYSED");
    CHECK (v.delivery == "STEMS NOT ANALYSED");
    CHECK (has (v.detail, "ANALYSE"));
    CHECK (v.canAnalyse);
    CHECK_FALSE (v.canCancel);
    CHECK_FALSE (v.warn);
}

TEST_CASE ("stems view: an armed pass waits for play, a running one counts up; both can be cancelled", "[ui][stems]")
{
    const auto waiting = viewOf (infoIn (StemsPhase::Waiting), dsp::StemsStatus::NoCache);
    CHECK (waiting.row == "PRESS PLAY");
    CHECK (waiting.delivery == "STEMS WAITING FOR PLAY");
    CHECK (waiting.canCancel);
    CHECK_FALSE (waiting.canAnalyse);

    auto running = infoIn (StemsPhase::Analysing);
    running.analysedSeconds = 72.4;
    const auto v = viewOf (running, dsp::StemsStatus::NoCache);
    CHECK (v.row == "ANALYSING 1:12");
    CHECK (v.delivery == "STEMS ANALYSING 1:12");
    CHECK (has (v.detail, "11:39"));   // the longest pass at this rate
    CHECK (v.canCancel);
    CHECK_FALSE (v.canAnalyse);
    CHECK_FALSE (v.warn);
}

TEST_CASE ("stems view: a cache in use shows the stretch it covers", "[ui][stems]")
{
    for (auto layer : { dsp::StemsStatus::Active, dsp::StemsStatus::Waiting, dsp::StemsStatus::NoCache })
    {
        // Waiting: stopped or outside the stretch; NoCache: the audio thread has not taken it yet.
        const auto v = viewOf (infoIn (StemsPhase::Ready), layer);
        CHECK (v.row == "CACHED");
        CHECK (v.delivery == "STEMS CACHED 0:00-3:42");
        CHECK (has (v.detail, "0:00-3:42"));
        CHECK (v.canAnalyse);   // analyse again replaces it
        CHECK_FALSE (v.canCancel);
        CHECK_FALSE (v.warn);
    }
}

TEST_CASE ("stems view: stale audio, another rate, a missing cache and an unsaved one warn", "[ui][stems]")
{
    const auto stale = viewOf (infoIn (StemsPhase::Ready), dsp::StemsStatus::Stale);
    CHECK (stale.row == "STALE");
    CHECK (stale.delivery == "STEMS STALE 0:00-3:42");
    CHECK (has (stale.detail, "no longer matches"));
    CHECK (stale.warn);

    auto rate = infoIn (StemsPhase::Ready);
    rate.cacheSampleRate = 44100.0;
    const auto other = viewOf (rate, dsp::StemsStatus::Waiting);
    CHECK (other.row == "OTHER RATE");
    CHECK (other.delivery == "STEMS OTHER RATE");
    CHECK (has (other.detail, "44.1 kHz"));
    CHECK (has (other.detail, "48 kHz"));
    CHECK (other.warn);

    const auto missing = viewOf (infoIn (StemsPhase::Missing), dsp::StemsStatus::NoCache);
    CHECK (missing.row == "MISSING");
    CHECK (missing.delivery == "STEMS MISSING");
    CHECK (has (missing.detail, "not on this computer"));
    CHECK (missing.warn);
    CHECK (missing.canAnalyse);

    auto unsaved = infoIn (StemsPhase::Ready);
    unsaved.saveFailed = true;
    const auto u = viewOf (unsaved);
    CHECK (u.row == "CACHED");
    CHECK (has (u.detail, "not saved"));
    CHECK (u.warn);

    const auto loading = viewOf (infoIn (StemsPhase::Loading), dsp::StemsStatus::NoCache);
    CHECK (loading.row == "LOADING");
    CHECK (loading.delivery == "STEMS LOADING");
    CHECK_FALSE (loading.warn);
}

TEST_CASE ("stems view: how the last pass ended is said when it was cut short", "[ui][stems]")
{
    auto i = infoIn (StemsPhase::Ready);
    i.lastEnd = dsp::CaptureEnd::Stopped;
    const auto normal = viewOf (i).detail;
    i.lastEnd = dsp::CaptureEnd::Jumped;
    CHECK (has (viewOf (i).detail, "seek or loop"));
    i.lastEnd = dsp::CaptureEnd::Overflow;
    CHECK (has (viewOf (i).detail, "fell behind"));
    i.lastEnd = dsp::CaptureEnd::Full;
    CHECK (has (viewOf (i).detail, "11:39 limit"));
    CHECK_FALSE (has (normal, "seek"));
    CHECK_FALSE (has (normal, "fell behind"));
    CHECK_FALSE (has (normal, "limit"));
}

TEST_CASE ("stems view: TRACK has no STEMS, so nothing to analyse", "[ui][stems]")
{
    for (auto phase : { StemsPhase::Idle, StemsPhase::Ready, StemsPhase::Missing })
    {
        const auto v = viewOf (infoIn (phase), dsp::StemsStatus::NoCache, engine::LatencyMode::Track);
        CHECK (v.row == "MIX/MASTER");
        CHECK (v.delivery.empty());
        CHECK (has (v.detail, "MIX and MASTER"));
        CHECK_FALSE (v.canAnalyse);
        CHECK_FALSE (v.canCancel);
    }
    // A pass caught by the switch to TRACK (before the re-prepare ends it) can still be cancelled.
    CHECK (viewOf (infoIn (StemsPhase::Waiting), dsp::StemsStatus::NoCache, engine::LatencyMode::Track).canCancel);
}

TEST_CASE ("stems overview columns: the mean of the frames under each column", "[ui][stems]")
{
    using P = dsp::StemPresence;
    const std::vector<P> frames { P { 0, 10, 255, 0 }, P { 100, 20, 255, 0 }, P { 50, 30, 0, 0 }, P { 51, 40, 0, 0 } };
    const auto two = overviewColumns (frames, 2);
    REQUIRE (two.size() == 2u);
    CHECK (two[0] == P { 50, 15, 255, 0 });
    CHECK (two[1] == P { 51, 35, 0, 0 });   // 50.5 rounds to 51

    const auto eight = overviewColumns (frames, 8);   // fewer frames than columns: each repeats
    REQUIRE (eight.size() == 8u);
    CHECK (eight[0] == frames[0]);
    CHECK (eight[1] == frames[0]);
    CHECK (eight[6] == frames[3]);
    CHECK (eight[7] == frames[3]);

    CHECK (overviewColumns ({}, 10).empty());
    CHECK (overviewColumns (frames, 0).empty());
}

TEST_CASE ("stems playhead: x inside the analysed stretch, none outside", "[ui][stems]")
{
    CHECK_THAT (timelineX (48000, 48000, 148000, 500.0f), WithinAbs (0.0, 1e-4));
    CHECK_THAT (timelineX (98000, 48000, 148000, 500.0f), WithinAbs (250.0, 1e-3));
    CHECK (timelineX (47999, 48000, 148000, 500.0f) < 0.0f);
    CHECK (timelineX (148000, 48000, 148000, 500.0f) < 0.0f);
    CHECK (timelineX (-1, 48000, 148000, 500.0f) < 0.0f);   // the host gave no position
    CHECK (timelineX (100, 0, 0, 500.0f) < 0.0f);            // no stretch
}

TEST_CASE ("stems names, parameter ids and accessibility labels", "[ui][stems]")
{
    CHECK (stemLabel (dsp::kStemVoc) == std::string ("VOCALS"));
    CHECK (stemLabel (dsp::kStemBass) == std::string ("BASS"));
    CHECK (stemLabel (dsp::kStemDrm) == std::string ("DRUMS"));
    CHECK (stemLabel (dsp::kStemOth) == std::string ("OTHER"));
    CHECK (stemParamId (dsp::kStemVoc, "gain") == "stems.voc.gain");
    CHECK (stemParamId (dsp::kStemDrm, "tilt") == "stems.drm.tilt");
    CHECK (stemParamId (dsp::kStemOth, "gain") == "stems.oth.gain");
    CHECK (accessibleStemLabel (dsp::kStemVoc, false, -3.04f) == "Vocals gain, -3.0 dB");
    CHECK (accessibleStemLabel (dsp::kStemBass, true, 1.5f) == "Bass tilt, +1.5 dB per octave");
    CHECK (accessibleStemsRowLabel (100.0f, true) == "Stems, depth 100 percent");
    CHECK (accessibleStemsRowLabel (40.0f, false) == "Stems, off, depth 40 percent");
}
