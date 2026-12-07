#pragma once
// STEMS UI model (module 22c): pure logic under the STEMS row, its editor and the delivery bar.
// No JUCE. Phase 4: one STEMS layer that expands into 4 sub-rows; a mask preview strip of 4
// colourless bands over time; the delivery bar carries the cache state. Phase 5: STEMS runs in
// MIX and MASTER only, so TRACK shows the row greyed with nothing to analyse.
//
// One status, three lengths: `row` fits the 96 px stats column, `delivery` the bar along the
// bottom, `detail` the editor's status line (it says what to do next).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "dsp/layers/StemsLayer.h"
#include "dsp/stems/Overview.h"
#include "engine/Engine.h"
#include "processor/StemsSession.h"
#include "ui/model/UiModel.h"

namespace strat3::ui {

struct StemsView
{
    std::string row, delivery, detail;
    bool canAnalyse = false, canCancel = false;
    bool warn = false;   // drawn in the signal colour: the masks are not doing what they should
};

/** "m:ss", rounded to the nearest second (a 2 s pass ends at 1.995 s and must read 0:02).
 *  Negative reads 0:00, NaN "--:--". Minutes do not roll over into hours. */
inline std::string formatClock (double seconds)
{
    if (std::isnan (seconds))
        return "--:--";
    const long long s = std::max (0LL, std::llround (seconds));
    const long long ss = s % 60;
    return std::to_string (s / 60) + ":" + (ss < 10 ? "0" : "") + std::to_string (ss);
}

namespace detail {

inline std::string formatKhz (double hz)
{
    const double k = std::round (hz / 100.0) / 10.0;
    return k == std::floor (k) ? fixed (k, 0) + " kHz" : fixed (k, 1) + " kHz";
}

/** Why the last pass stopped early, or "" when it ended normally (stop, cancel, none). */
inline std::string passEndNote (dsp::CaptureEnd end, double budgetSeconds)
{
    switch (end)
    {
        case dsp::CaptureEnd::Jumped:   return " The last pass ended at a seek or loop.";
        case dsp::CaptureEnd::Overflow: return " The last pass ended early: analysis fell behind playback.";
        case dsp::CaptureEnd::Full:     return " The last pass reached the " + formatClock (budgetSeconds) + " limit.";
        case dsp::CaptureEnd::None: case dsp::CaptureEnd::Stopped: case dsp::CaptureEnd::Cancelled: break;
    }
    return {};
}

} // namespace detail

/** What the row, the delivery bar and the editor say. `layer` is what the audio thread did
 *  with the cache in its last block; `sampleRate` the rate the engine runs at (0 unknown). */
inline StemsView stemsView (const processor::StemsInfo& info, dsp::StemsStatus layer,
                            engine::LatencyMode mode, double sampleRate)
{
    using processor::StemsPhase;
    StemsView v;
    const bool passOpen = info.phase == StemsPhase::Waiting || info.phase == StemsPhase::Analysing;
    v.canCancel = passOpen;   // a pass caught by a switch to TRACK can still be dropped

    if (mode == engine::LatencyMode::Track)
    {
        v.row = "MIX/MASTER";
        v.detail = "STEMS runs in MIX and MASTER only: switch the latency mode to use it.";
        return v;
    }

    v.canAnalyse = ! passOpen;
    const std::string stretch = formatClock (info.cacheStartSeconds) + "-" + formatClock (info.cacheEndSeconds);
    const std::string endNote = detail::passEndNote (info.lastEnd, info.budgetSeconds);
    switch (info.phase)
    {
        case StemsPhase::Idle:
            v.row = "NOT ANALYSED";
            v.delivery = "STEMS NOT ANALYSED";
            v.detail = "Press ANALYSE, then play the song through once. STEMS applies its masks "
                       "wherever that stretch plays." + endNote;
            break;
        case StemsPhase::Waiting:
            v.row = "PRESS PLAY";
            v.delivery = "STEMS WAITING FOR PLAY";
            v.detail = "Armed: the pass starts when the host plays. Stop the host to finish it.";
            break;
        case StemsPhase::Analysing:
            v.row = "ANALYSING " + formatClock (info.analysedSeconds);
            v.delivery = "STEMS " + v.row;
            v.detail = "Listening: " + formatClock (info.analysedSeconds) + " of at most "
                       + formatClock (info.budgetSeconds) + ". Stop the host to finish; a jump in the "
                       "timeline ends the pass.";
            break;
        case StemsPhase::Loading:
            v.row = "LOADING";
            v.delivery = "STEMS LOADING";
            v.detail = "Reading this project's saved masks.";
            break;
        case StemsPhase::Missing:
            v.row = "MISSING";
            v.delivery = "STEMS MISSING";
            v.detail = "This project's masks are not on this computer. Press ANALYSE to make them again.";
            v.warn = true;
            break;
        case StemsPhase::Ready:
        {
            const bool otherRate = sampleRate > 0.0 && std::abs (info.cacheSampleRate - sampleRate) > 0.5;
            if (otherRate)
            {
                v.row = "OTHER RATE";
                v.delivery = "STEMS OTHER RATE";
                v.detail = "The masks were made at " + detail::formatKhz (info.cacheSampleRate) + "; the session runs at "
                           + detail::formatKhz (sampleRate) + ". STEMS is bypassed until you analyse again.";
                v.warn = true;
            }
            else if (layer == dsp::StemsStatus::Stale)
            {
                v.row = "STALE";
                v.delivery = "STEMS STALE " + stretch;
                v.detail = "The audio no longer matches the analysed pass (" + stretch + "), so STEMS fades "
                           "out. Analyse again after changing the mix.";
                v.warn = true;
            }
            else
            {
                v.row = "CACHED";
                v.delivery = "STEMS CACHED " + stretch;
                v.detail = "Masks cached for " + stretch + ". STEMS applies them while the host plays inside "
                           "that stretch.";
            }
            if (info.saveFailed)
            {
                v.detail += " The masks could not be written to disk: they work now but are not saved with the project.";
                v.warn = true;
            }
            v.detail += endNote;
            break;
        }
    }
    return v;
}

/** The overview resampled to `columns` pixel columns: the rounded mean of the frames under
 *  each column; with fewer frames than columns, each frame repeats. */
inline std::vector<dsp::StemPresence> overviewColumns (const std::vector<dsp::StemPresence>& frames, int columns)
{
    if (frames.empty() || columns <= 0)
        return {};
    const auto n = static_cast<long long> (frames.size());
    std::vector<dsp::StemPresence> out (static_cast<std::size_t> (columns));
    for (long long c = 0; c < columns; ++c)
    {
        const long long begin = c * n / columns;
        const long long end = std::max (begin + 1, (c + 1) * n / columns);
        for (std::size_t s = 0; s < static_cast<std::size_t> (dsp::kStems); ++s)
        {
            long long sum = 0;
            for (long long f = begin; f < end; ++f)
                sum += frames[static_cast<std::size_t> (f)][s];
            const double mean = static_cast<double> (sum) / static_cast<double> (end - begin);
            out[static_cast<std::size_t> (c)][s] = static_cast<std::uint8_t> (std::lround (mean));
        }
    }
    return out;
}

/** x of timeline sample `at` across `width` for the stretch [start, end); negative when `at`
 *  is outside it, unknown (-1) or there is no stretch. */
inline float timelineX (std::int64_t at, std::int64_t start, std::int64_t end, float width)
{
    if (at < 0 || end <= start || at < start || at >= end)
        return -1.0f;
    return static_cast<float> (static_cast<double> (at - start) / static_cast<double> (end - start)) * width;
}

inline const char* stemLabel (int stem)
{
    static constexpr const char* labels[] { "VOCALS", "BASS", "DRUMS", "OTHER" };
    return stem >= 0 && stem < dsp::kStems ? labels[stem] : "";
}

/** "stems.voc.gain": the frozen parameter ids (tests/golden/param_ids_v1.txt). */
inline std::string stemParamId (int stem, const char* what)
{
    static constexpr const char* ids[] { "voc", "bass", "drm", "oth" };
    if (stem < 0 || stem >= dsp::kStems)
        return {};
    return std::string ("stems.") + ids[stem] + "." + what;
}

/** Screen-reader label of a stem control: "Vocals gain, -3.0 dB", "Bass tilt, +1.5 dB per octave". */
inline std::string accessibleStemLabel (int stem, bool tilt, float value)
{
    static constexpr const char* names[] { "Vocals", "Bass", "Drums", "Other" };
    if (stem < 0 || stem >= dsp::kStems)
        return {};
    return std::string (names[stem]) + (tilt ? " tilt, " : " gain, ") + formatDb (value, 1, true)
           + (tilt ? " dB per octave" : " dB");
}

/** Screen-reader label of the STEMS row, in the layers' form (accessibleLayerLabel). */
inline std::string accessibleStemsRowLabel (float depth, bool on)
{
    return std::string ("Stems") + (on ? "" : ", off") + ", depth " + formatPercent (depth) + " percent";
}

} // namespace strat3::ui
