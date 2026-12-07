#include "ui/native/StemsEditor.h"

#include "ui/native/Theme.h"

namespace strat3::ui {

namespace {

constexpr int kPad = 12, kCaptionY = 8, kCaptionH = 14, kTop = 26;
constexpr int kNameW = 72, kHandleW = 160, kHandleH = 18, kGap = 10;
constexpr int kAxisH = 14, kButtonW = 96, kButtonH = 28;
constexpr int kMinLaneH = 24, kMaxLaneH = 48;

} // namespace

StemsEditor::StemsEditor (juce::AudioProcessorValueTreeState& state)
{
    auto param = [&state] (const std::string& id) -> juce::RangedAudioParameter&
    {
        auto* p = state.getParameter (id);
        jassert (p != nullptr);
        return *p;
    };
    auto dbText = [] (float v) { return juce::String (formatDb (v, 1, true)); };
    for (int s = 0; s < dsp::kStems; ++s)
    {
        const auto i = static_cast<std::size_t> (s);
        // Same steps as the trims: 0.5 coarse, 0.1 fine (the parameter's own grid).
        gains[i] = std::make_unique<ValueHandle> (param (stemParamId (s, "gain")), 0.5f, 0.1f);
        tilts[i] = std::make_unique<ValueHandle> (param (stemParamId (s, "tilt")), 0.5f, 0.1f);
        gains[i]->format = dbText;
        tilts[i]->format = dbText;
        addAndMakeVisible (*gains[i]);
        addAndMakeVisible (*tilts[i]);
    }
    button.onClick = [this]
    {
        // The view decides: a pass that is open is cancelled, else a new one is armed.
        if (view.canCancel)
        {
            if (onCancel)
                onCancel();
        }
        else if (view.canAnalyse && onAnalyse)
            onAnalyse();
    };
    button.setEnabled (false);   // until the first view says what it can do
    addAndMakeVisible (button);
    refresh (false);
}

StemsEditor::~StemsEditor() = default;

void StemsEditor::setView (const StemsView& next)
{
    const bool textChanged = next.detail != view.detail || next.warn != view.warn;
    view = next;
    const juce::String label = view.canCancel ? "CANCEL" : "ANALYSE";
    if (button.getButtonText() != label)
        button.setButtonText (label);
    button.setEnabled (view.canCancel || view.canAnalyse);
    button.setTitle (label == "CANCEL" ? "Cancel the stems analysis" : "Analyse stems");
    if (textChanged)
        repaint (status);
}

void StemsEditor::setOverview (processor::StemsOverview next)
{
    fetched = true;
    if (next.frames == overview.frames && next.startSample == overview.startSample && next.sampleRate == overview.sampleRate)
    {
        overview.revision = next.revision;   // nothing to redraw
        return;
    }
    overview = std::move (next);
    rebuildLanes();
    setPlayhead (playhead);
    repaint();
}

std::int64_t StemsEditor::stretchEnd() const noexcept
{
    const auto n = static_cast<std::int64_t> (overview.frames.size());
    return n == 0 ? overview.startSample : overview.startSample + (n - 1) * dsp::kMaskHop + dsp::kMaskFft;
}

juce::Rectangle<int> StemsEditor::playheadArea (float x) const
{
    return { strip.getX() + static_cast<int> (x) - 1, strip.getY(), 3, strip.getHeight() };
}

void StemsEditor::setPlayhead (std::int64_t sample)
{
    playhead = sample;
    const float x = overview.frames.empty()
                        ? -1.0f
                        : timelineX (sample, overview.startSample, stretchEnd(), static_cast<float> (strip.getWidth()));
    if (static_cast<int> (x) == static_cast<int> (playX) && (x < 0.0f) == (playX < 0.0f))
    {
        playX = x;
        return;
    }
    if (playX >= 0.0f)
        repaint (playheadArea (playX));
    playX = x;
    if (playX >= 0.0f)
        repaint (playheadArea (playX));
}

void StemsEditor::refresh (bool stemsOn)
{
    for (int s = 0; s < dsp::kStems; ++s)
    {
        const auto i = static_cast<std::size_t> (s);
        gains[i]->setAccent (stemsOn);
        tilts[i]->setAccent (stemsOn);
        const juce::String g (accessibleStemLabel (s, false, gains[i]->value()));
        const juce::String t (accessibleStemLabel (s, true, tilts[i]->value()));
        if (gains[i]->getTitle() != g)
            gains[i]->setTitle (g);
        if (tilts[i]->getTitle() != t)
            tilts[i]->setTitle (t);
    }
}

void StemsEditor::rebuildLanes()
{
    if (strip.isEmpty() || laneH <= 1)
    {
        lanes = {};
        return;
    }
    lanes = juce::Image (juce::Image::RGB, strip.getWidth(), strip.getHeight(), true);
    juce::Graphics g (lanes);
    g.fillAll (theme::kBase);
    const auto columns = overviewColumns (overview.frames, strip.getWidth());
    // Colourless (Phase 4): brightness is how much of the spectrum the stem holds there.
    for (std::size_t x = 0; x < columns.size(); ++x)
        for (int s = 0; s < dsp::kStems; ++s)
        {
            const auto v = columns[x][static_cast<std::size_t> (s)];
            if (v == 0)
                continue;
            g.setColour (theme::kText.withAlpha (static_cast<float> (v) / static_cast<float> (dsp::kMaskFull)));
            g.fillRect (static_cast<int> (x), s * laneH, 1, laneH - 1);   // 1 px of base between lanes
        }
}

void StemsEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::kBase);
    g.setColour (theme::kRule);
    g.fillRect (0, 0, getWidth(), 1);

    const int gainX = kPad + kNameW + kGap, tiltX = gainX + kHandleW + kGap;
    g.setColour (theme::kSecondary);
    g.setFont (theme::label (10.0f));
    g.drawText ("GAIN dB", gainX, kCaptionY, kHandleW, kCaptionH, juce::Justification::centredLeft, false);
    g.drawText ("TILT dB/OCT", tiltX, kCaptionY, kHandleW, kCaptionH, juce::Justification::centredLeft, false);
    g.drawText ("MASK PREVIEW", strip.getX(), kCaptionY, std::max (0, strip.getWidth()), kCaptionH, juce::Justification::centredLeft, false);

    g.setFont (theme::label (11.0f, true));
    g.setColour (theme::kText);
    for (int s = 0; s < dsp::kStems; ++s)
        g.drawText (stemLabel (s), kPad, kTop + s * laneH, kNameW, laneH, juce::Justification::centredLeft, false);

    if (! strip.isEmpty())
    {
        if (lanes.isValid())
            g.drawImageAt (lanes, strip.getX(), strip.getY());
        if (overview.frames.empty())
        {
            g.setColour (theme::kSecondary);
            g.setFont (theme::mono (11.0f));
            g.drawText ("NO MASKS", strip, juce::Justification::centred, false);
        }
        else
        {
            g.setColour (theme::kSecondary);
            g.setFont (theme::mono (10.0f));
            const auto rate = overview.sampleRate > 0.0 ? overview.sampleRate : 1.0;
            const auto axis = juce::Rectangle<int> (strip.getX(), strip.getBottom() + 2, strip.getWidth(), kAxisH);
            g.drawText (formatClock (static_cast<double> (overview.startSample) / rate), axis, juce::Justification::centredLeft, false);
            g.drawText (formatClock (static_cast<double> (stretchEnd()) / rate), axis, juce::Justification::centredRight, false);
        }
        if (playX >= 0.0f)
        {
            g.setColour (theme::kSignal);
            g.fillRect (strip.getX() + static_cast<int> (playX), strip.getY(), 1, strip.getHeight());
        }
        g.setColour (theme::kRule);
        g.drawRect (strip.expanded (1), 1);
    }

    g.setColour (view.warn ? theme::kSignal : theme::kSecondary);
    g.setFont (theme::label (11.0f));
    g.drawFittedText (view.detail, status, juce::Justification::centredLeft, 2, 0.9f);
}

void StemsEditor::resized()
{
    const int w = getWidth(), h = getHeight();
    const int footer = kAxisH + 4 + kGap + kButtonH + kGap;
    laneH = std::clamp ((h - kTop - footer) / dsp::kStems, kMinLaneH, kMaxLaneH);
    const int gainX = kPad + kNameW + kGap, tiltX = gainX + kHandleW + kGap;
    for (int s = 0; s < dsp::kStems; ++s)
    {
        const auto i = static_cast<std::size_t> (s);
        const int y = kTop + s * laneH + (laneH - kHandleH) / 2;
        gains[i]->setBounds (gainX, y, kHandleW, kHandleH);
        tilts[i]->setBounds (tiltX, y, kHandleW, kHandleH);
    }
    const int stripX = tiltX + kHandleW + 2 * kGap;
    strip = { stripX, kTop, std::max (0, w - kPad - stripX), laneH * dsp::kStems };
    const int buttonY = strip.getBottom() + kAxisH + 4 + kGap;
    button.setBounds (w - kPad - kButtonW, buttonY, kButtonW, kButtonH);
    status = { kPad, buttonY - 4, std::max (0, button.getX() - kGap - kPad), kButtonH + 8 };
    rebuildLanes();
    setPlayhead (playhead);
}

} // namespace strat3::ui
