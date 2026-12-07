#pragma once
// STEMS editor (module 22c): what the STEMS row opens into. Phase 4: four stem sub-rows
// (VOCALS, BASS, DRUMS, OTHER), each with gain (+-12 dB) and tilt (+-6 dB/oct), and a mask
// preview strip of 4 colourless lanes over the analysed stretch, one per sub-row, with the
// host's playhead. Below them the status line and ANALYSE / CANCEL.
// It shows what the editor's tick hands it (setView, setOverview, setPlayhead) and calls
// onAnalyse / onCancel; it never talks to the processor. Message thread only.
#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "ui/model/StemsModel.h"
#include "ui/native/ValueHandle.h"

namespace strat3::ui {

class StemsEditor final : public juce::Component
{
public:
    explicit StemsEditor (juce::AudioProcessorValueTreeState&);
    ~StemsEditor() override;

    int controlCount() const noexcept { return 2 * dsp::kStems; }
    ValueHandle& gain (int stem) { return *gains[index (stem)]; }
    ValueHandle& tilt (int stem) { return *tilts[index (stem)]; }
    juce::TextButton& analyseButton() noexcept { return button; }
    juce::String statusText() const { return view.detail; }

    /** Frames of the overview on show (0 for none). */
    int overviewFrames() const noexcept { return static_cast<int> (overview.frames.size()); }
    /** The playhead's x from the strip's left edge; negative when it is outside the stretch. */
    float playheadX() const noexcept { return playX; }
    /** The mask preview strip, in this component's coordinates: lane s is the s-th quarter. */
    juce::Rectangle<int> maskStripBounds() const noexcept { return strip; }

    /** The overview's revision, to fetch a new one only when it changes; false before the first. */
    bool hasOverview() const noexcept { return fetched; }
    std::uint32_t overviewRevision() const noexcept { return overview.revision; }

    void setView (const StemsView&);
    void setOverview (processor::StemsOverview);
    /** The host's timeline position (-1 none). */
    void setPlayhead (std::int64_t sample);
    /** Accessible titles from the parameter values (host automation moves them too); the
     *  handles carry the accent while STEMS is on. */
    void refresh (bool stemsOn);

    std::function<void()> onAnalyse, onCancel;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static std::size_t index (int stem) noexcept
    {
        return static_cast<std::size_t> (std::clamp (stem, 0, dsp::kStems - 1));
    }
    void rebuildLanes();
    std::int64_t stretchEnd() const noexcept;
    juce::Rectangle<int> playheadArea (float x) const;

    std::array<std::unique_ptr<ValueHandle>, dsp::kStems> gains, tilts;
    juce::TextButton button { "ANALYSE" };
    StemsView view;
    processor::StemsOverview overview;
    bool fetched = false;
    juce::Image lanes;   // the overview drawn at the strip's size (rebuilt on change / resize)
    juce::Rectangle<int> strip, status;
    int laneH = 0;
    float playX = -1.0f;
    std::int64_t playhead = -1;
};

} // namespace strat3::ui
