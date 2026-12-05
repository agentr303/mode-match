#include "SpiralView.h"

using namespace rk;

namespace
{
constexpr float twoPi = juce::MathConstants<float>::twoPi;

// Hue by pitch class in circle-of-fifths order: C, G, D ... sit next to each other on the colour wheel.
juce::Colour pitchColour(int pc, float stability, float alpha)
{
    const float hue = static_cast<float>((((pc % 12) + 12) % 12 * 7) % 12) / 12.0f;
    return juce::Colour::fromHSV(hue, 0.55f, 0.55f + 0.45f * juce::jlimit(0.0f, 1.0f, stability), alpha);
}

juce::Colour centsColour(float cents)
{
    const float a = std::abs(cents);
    return a < 3.0f ? theme::green : (a < 12.0f ? theme::amber : theme::red);
}
} // namespace

SpiralView::SpiralView()
{
    legendButton.setTooltip("What the spiral's symbols mean");
    legendButton.setClickingTogglesState(true);
    legendButton.setColour(juce::TextButton::buttonColourId, theme::well);
    legendButton.setColour(juce::TextButton::buttonOnColourId, theme::amber);
    legendButton.setColour(juce::TextButton::textColourOffId, theme::ink);
    legendButton.setColour(juce::TextButton::textColourOnId, theme::desk);
    legendButton.onClick = [this]
    {
        showLegend = legendButton.getToggleState();
        repaint();
    };
    addAndMakeVisible(legendButton);
}

void SpiralView::resized()
{
    legendButton.setBounds(10, getHeight() - 36, 26, 26);
}

void SpiralView::update(const Snapshot& s, ViewMode mode, float a4, const SpiralSettings& newSettings)
{
    data = s;
    viewMode = mode;
    referenceA4 = a4;
    settings = newSettings;

    // Pitch-class petals: the notes' levels (or, showing all peaks, the partials') folded to 12 classes, with a peak hold
    // that falls ~15 % per frame. Harmonics stay out of the notes' petals: a 7th harmonic is not a played B-flat.
    std::array<float, 12> now {};
    const auto fold = [&now](float midi, float level)
    {
        const int pc = ((static_cast<int>(std::lround(midi)) % 12) + 12) % 12;
        now[static_cast<std::size_t>(pc)] += level;
    };
    if (settings.display == rk::SpiralDisplay::allPeaks)
        for (const auto& p : data.partials)
            fold(p.midi, p.level);
    else
        for (const auto& n : data.notes)
            fold(n.midi, n.level);
    float maxNow = 0.0f;
    for (auto v : now)
        maxNow = std::max(maxNow, v);
    for (int i = 0; i < 12; ++i)
    {
        const float v = maxNow > 0.0f ? now[static_cast<std::size_t>(i)] / maxNow * juce::jmin(1.0f, maxNow) : 0.0f;
        pcEnergy[static_cast<std::size_t>(i)] = std::max(pcEnergy[static_cast<std::size_t>(i)] * 0.85f, v);
    }

    // Tuner and drift ring: smooth the YIN reading.
    if (data.pitch.valid && data.pitch.clarity > 0.6f)
    {
        if (! tunerValid || std::abs(data.pitch.midi - tunerMidi) > 0.6f)
            tunerMidi = data.pitch.midi;
        else
            tunerMidi += (data.pitch.midi - tunerMidi) * 0.35f;
        tunerValid = true;
        tunerCents = (tunerMidi - std::round(tunerMidi)) * 100.0f;
    }
    else if (data.inputLevel < 1.0e-3f)
        tunerValid = false;
    repaint();
}

void SpiralView::paintBlob(juce::Graphics& g, juce::Point<float> pos, float midi, float level, float stability, bool outOfScale)
{
    const float size = 3.0f + 11.0f * level;
    const int pc = ((static_cast<int>(std::lround(midi)) % 12) + 12) % 12;
    juce::Colour c = pitchColour(pc, stability, 1.0f);
    if (viewMode == ViewMode::tune)
        c = centsColour(std::abs(midi - std::round(midi)) * 100.0f);
    g.setColour(c.withAlpha(0.18f * level));
    g.fillEllipse(juce::Rectangle<float>(size * 2.4f, size * 2.4f).withCentre(pos));
    g.setColour(c.withAlpha(0.35f + 0.65f * level));
    g.fillEllipse(juce::Rectangle<float>(size, size).withCentre(pos));
    if (outOfScale && level > 0.15f)
    {
        g.setColour(theme::red.withAlpha(0.4f + 0.6f * level));
        g.drawEllipse(juce::Rectangle<float>(size + 6.0f, size + 6.0f).withCentre(pos), 1.6f);
    }
}

float SpiralView::angleFor(float midiOrPc) const
{
    return twoPi * std::fmod(midiOrPc - static_cast<float>(settings.topNote) + 1200.0f, 12.0f) / 12.0f; // clockwise from 12 o'clock
}

float SpiralView::radiusFor(float midi, float radius) const
{
    const float span = juce::jmax(12.0f, settings.highMidi - settings.lowMidi);
    return radius * (0.14f + 0.78f * juce::jlimit(0.0f, 1.0f, (midi - settings.lowMidi) / span));
}

juce::Point<float> SpiralView::pointFor(float midi, juce::Point<float> centre, float radius) const
{
    const float angle = angleFor(midi);
    const float r = radiusFor(midi, radius);
    return { centre.x + r * std::sin(angle), centre.y - r * std::cos(angle) };
}

juce::String SpiralView::labelFor(int pc) const
{
    // Tune mode names notes as the player reads them (written pitch).
    return noteName(viewMode == ViewMode::tune ? pc + settings.transpose : pc);
}

void SpiralView::geometry(juce::Point<float>& centre, float& radius) const
{
    const auto bounds = getLocalBounds().toFloat();
    centre = bounds.getCentre();
    radius = juce::jmin(bounds.getWidth(), bounds.getHeight()) * 0.5f - 34.0f;
}

void SpiralView::mouseDown(const juce::MouseEvent& e)
{
    if (showLegend) // a click anywhere closes the legend
    {
        showLegend = false;
        legendButton.setToggleState(false, juce::dontSendNotification);
        repaint();
        return;
    }
    if (viewMode != ViewMode::tune || onTargetClicked == nullptr)
        return;
    juce::Point<float> centre;
    float radius = 0.0f;
    geometry(centre, radius);
    const auto d = e.position - centre;
    if (d.getDistanceFromOrigin() < radius * 0.3f || d.getDistanceFromOrigin() > radius + 40.0f)
        return; // the tuner box or outside the spiral
    float a = std::atan2(d.x, -d.y);
    if (a < 0.0f)
        a += twoPi;
    const int pc = (static_cast<int>(std::lround(a / twoPi * 12.0f)) + settings.topNote) % 12;
    onTargetClicked(pc == settings.target ? -1 : pc);
}

void SpiralView::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    theme::drawPanel(g, bounds);
    juce::Point<float> centre;
    float radius = 0.0f;
    geometry(centre, radius);
    if (radius < 40.0f)
        return;

    g.setColour(theme::well);
    g.fillEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre));

    // The song's scale, shaded as wedges behind everything; the tonic stronger.
    const auto& summary = data.summary;
    std::array<bool, 12> inScale {};
    int tonic = -1;
    if (summary.valid)
    {
        for (int pc : summary.scale())
            inScale[static_cast<std::size_t>(pc)] = true;
        tonic = summary.tonic();
    }
    const auto keyCol = theme::keyColour(summary.valid ? summary.displayCamelotKey() : -1);
    for (int pc = 0; pc < 12; ++pc)
    {
        const float a = angleFor(static_cast<float>(pc));
        const float a0 = a - twoPi / 24.0f, a1 = a + twoPi / 24.0f;
        const auto disc = juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre);
        if (inScale[static_cast<std::size_t>(pc)])
        {
            juce::Path wedge;
            wedge.addPieSegment(disc, a0, a1, 0.12f);
            g.setColour(keyCol.withAlpha(pc == tonic ? 0.16f : 0.07f));
            g.fillPath(wedge);
        }
        if (viewMode == ViewMode::tune && pc == settings.target)
        {
            juce::Path wedge;
            wedge.addPieSegment(disc, a0, a1, 0.12f);
            g.setColour(theme::amber.withAlpha(0.12f));
            g.fillPath(wedge);
            g.setColour(theme::amber.withAlpha(0.7f));
            g.strokePath(wedge, juce::PathStrokeType(1.5f));
        }
        g.setColour(theme::line.withAlpha(0.8f));
        g.drawLine(centre.x + radius * 0.12f * std::sin(a), centre.y - radius * 0.12f * std::cos(a), centre.x + radius * std::sin(a),
                   centre.y - radius * std::cos(a), 1.0f);
    }

    // The key heard now, when it is not the song key: its scale ticked inside the rim.
    const int songKey = summary.valid ? summary.majorMinorKey : -1;
    if (data.localKey >= 0 && summary.valid && data.localKey != songKey && data.localKey != summary.displayCamelotKey())
    {
        const auto iv = modeIntervals(keyIsMinor(data.localKey) ? Mode::aeolian : Mode::ionian);
        for (int step : iv)
        {
            const int pc = (keyTonic(data.localKey) + step) % 12;
            const float a = angleFor(static_cast<float>(pc));
            const float r0 = radius - (step == 0 ? 14.0f : 9.0f), r1 = radius - 1.0f;
            g.setColour(theme::keyColour(data.localKey).withAlpha(0.95f));
            g.drawLine(centre.x + r0 * std::sin(a), centre.y - r0 * std::cos(a), centre.x + r1 * std::sin(a), centre.y - r1 * std::cos(a),
                       step == 0 ? 4.0f : 2.5f);
        }
    }

    // Pitch-class petals on the rim.
    for (int pc = 0; pc < 12; ++pc)
    {
        const float e = pcEnergy[static_cast<std::size_t>(pc)];
        if (e < 0.02f)
            continue;
        const float a = angleFor(static_cast<float>(pc));
        juce::Path arc;
        const float r = radius + 4.0f + 7.0f * e;
        arc.addCentredArc(centre.x, centre.y, r, r, 0.0f, a - twoPi * 0.035f, a + twoPi * 0.035f, true);
        g.setColour((inScale[static_cast<std::size_t>(pc)] || ! summary.valid ? theme::live : theme::red).withAlpha(0.25f + 0.65f * e));
        g.strokePath(arc, juce::PathStrokeType(2.0f + 10.0f * e, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    }

    // The spiral itself.
    juce::Path spiralPath;
    for (float m = settings.lowMidi; m <= settings.highMidi; m += 0.05f)
    {
        const auto p = pointFor(m, centre, radius);
        if (m == settings.lowMidi)
            spiralPath.startNewSubPath(p);
        else
            spiralPath.lineTo(p);
    }
    g.setColour(theme::line.brighter(0.35f));
    g.strokePath(spiralPath, juce::PathStrokeType(1.2f));

    // Note names round the outside; the characteristic note of a mode gets a dashed ring.
    for (int pc = 0; pc < 12; ++pc)
    {
        const float a = angleFor(static_cast<float>(pc));
        const float r = radius + 22.0f;
        const juce::Point<float> p { centre.x + r * std::sin(a), centre.y - r * std::cos(a) };
        const bool isTonic = pc == tonic;
        g.setColour(isTonic ? theme::amber : (inScale[static_cast<std::size_t>(pc)] ? theme::ink : theme::mute.withAlpha(0.6f)));
        g.setFont(theme::font(isTonic ? 15.0f : 13.0f, isTonic));
        g.drawText(labelFor(pc), juce::Rectangle<float>(36.0f, 18.0f).withCentre(p), juce::Justification::centred);
        if (summary.valid && summary.mode.modal && pc == summary.mode.characteristicPc)
        {
            juce::Path ring;
            ring.addEllipse(juce::Rectangle<float>(28.0f, 28.0f).withCentre(p));
            juce::Path dashed;
            const float dashes[] = { 3.0f, 3.0f };
            juce::PathStrokeType(1.4f).createDashedStroke(dashed, ring, dashes, 2);
            g.setColour(theme::amber);
            g.fillPath(dashed);
        }
    }

    const auto inRange = [this](float midi) { return midi >= settings.lowMidi - 0.5f && midi <= settings.highMidi + 0.5f; };
    const auto outOfScale = [&summary, &inScale](float midi)
    {
        const int pc = ((static_cast<int>(std::lround(midi)) % 12) + 12) % 12;
        return summary.valid && ! inScale[static_cast<std::size_t>(pc)];
    };
    if (settings.display == rk::SpiralDisplay::allPeaks)
    {
        // Every partial: quiet first so loud ones draw on top.
        for (auto it = data.partials.rbegin(); it != data.partials.rend(); ++it)
            if (inRange(it->midi))
                paintBlob(g, pointFor(it->midi, centre, radius), it->midi, it->level, it->stability, outOfScale(it->midi));
    }
    else
    {
        // Harmonics first, as faint rings in their note's colour (never flagged out of key: they were not played).
        if (settings.display == rk::SpiralDisplay::notesAndHarmonics)
            for (const auto& p : data.partials)
            {
                if (p.note < 0 || p.harmonic < 2 || p.note >= static_cast<int>(data.notes.size()) || ! inRange(p.midi))
                    continue;
                const auto& parent = data.notes[static_cast<std::size_t>(p.note)];
                const int pc = ((static_cast<int>(std::lround(parent.midi)) % 12) + 12) % 12;
                const float size = 4.0f + 7.0f * p.level;
                g.setColour(pitchColour(pc, parent.stability, 1.0f).withAlpha(0.25f + 0.4f * p.level));
                g.drawEllipse(juce::Rectangle<float>(size, size).withCentre(pointFor(p.midi, centre, radius)), 1.2f);
            }
        // Notes: quiet first. One whose fundamental is missing or faint gets a dashed ring: placed from its overtones.
        for (auto it = data.notes.rbegin(); it != data.notes.rend(); ++it)
        {
            if (! inRange(it->midi))
                continue;
            const auto pos = pointFor(it->midi, centre, radius);
            paintBlob(g, pos, it->midi, it->level, it->stability, outOfScale(it->midi));
            if (it->inferred)
            {
                const float size = 3.0f + 11.0f * it->level + 10.0f;
                juce::Path ring, dashed;
                ring.addEllipse(juce::Rectangle<float>(size, size).withCentre(pos));
                const float dashes[] = { 2.5f, 2.0f };
                juce::PathStrokeType(1.3f).createDashedStroke(dashed, ring, dashes, 2);
                g.setColour(theme::amber.withAlpha(0.85f));
                g.fillPath(dashed);
            }
        }
    }

    if (viewMode == ViewMode::tune)
        paintTuner(g, centre, radius);
    else
    {
        // Centre: what is heard now, inside the drift ring.
        paintDriftRing(g, centre, radius);
        auto c = juce::Rectangle<float>(radius * 0.5f, radius * 0.24f).withCentre(centre);
        g.setColour(theme::desk.withAlpha(0.85f));
        g.fillRoundedRectangle(c, 8.0f);
        g.setColour(theme::keyColour(data.localKey));
        g.setFont(theme::font(juce::jlimit(12.0f, 22.0f, radius * 0.075f), true));
        g.drawText(keyShortName(data.localKey), c.removeFromTop(c.getHeight() * 0.58f), juce::Justification::centredBottom);
        g.setColour(theme::mute);
        g.setFont(theme::font(juce::jlimit(10.0f, 14.0f, radius * 0.05f)));
        g.drawText("now  " + theme::chordName(data.chord), c, juce::Justification::centredTop);
    }

    // Corner labels.
    auto top = bounds.reduced(14.0f, 10.0f);
    g.setFont(theme::font(12.0f, true));
    g.setColour(theme::mute);
    g.drawText("SPIRAL  A4 = " + juce::String(referenceA4, 1) + " Hz", top.removeFromTop(16.0f), juce::Justification::topLeft);
    if (viewMode == ViewMode::lock)
    {
        g.setColour(theme::amber);
        g.drawText("SUMMARY LOCKED", bounds.reduced(14.0f, 10.0f).removeFromTop(16.0f), juce::Justification::topRight);
    }
    else if (viewMode == ViewMode::listen)
    {
        g.setColour(theme::live);
        g.drawText("LISTEN (not adding to the song)", bounds.reduced(14.0f, 10.0f).removeFromTop(16.0f), juce::Justification::topRight);
    }
    else if (viewMode == ViewMode::tune)
    {
        g.setColour(theme::mute);
        const juce::String target = settings.target >= 0 ? "target " + labelFor(settings.target) : juce::String("click a note to set a target");
        g.drawText(target + (settings.transpose != 0 ? "  |  " + settings.transpositionName : juce::String()),
                   bounds.reduced(14.0f, 10.0f).removeFromTop(16.0f), juce::Justification::topRight);
    }

    if (showLegend)
        paintLegend(g);
}

void SpiralView::paintLegend(juce::Graphics& g)
{
    // Every symbol the spiral draws, each beside a small copy of itself. Two columns when there is room.
    enum class Icon { none, dot, outOfKey, faint, harmonic, wedge, tonicLabel, otherLabel, characteristic, petal, redPetal,
                      localTicks, spiralLine, driftArc, readout, target, cents };
    struct Row
    {
        Icon icon;
        const char* text; // a row with Icon::none is a section heading
    };
    static constexpr Row rows[] = {
        { Icon::none, "NOTES" },
        { Icon::dot, "A note heard now: size = loudness, colour = the note, brighter = steadier pitch" },
        { Icon::outOfKey, "Red ring: the note is outside the song's key" },
        { Icon::faint, "Dashed ring: faint fundamental, the note is carried by its overtones" },
        { Icon::harmonic, "Faint ring: an overtone, in its note's colour (Notes + harmonics view)" },
        { Icon::none, "KEY AND SCALE" },
        { Icon::wedge, "Shaded slice: a note of the song's scale (the tonic's slice is darker)" },
        { Icon::tonicLabel, "Amber name: the song's tonic" },
        { Icon::otherLabel, "Dim name: a note outside the scale" },
        { Icon::characteristic, "Dashed circle on a name: the mode's characteristic note" },
        { Icon::petal, "Rim petal: how much of that note is sounding now (bigger = more)" },
        { Icon::redPetal, "Red petal: a note outside the key is sounding" },
        { Icon::localTicks, "Ticks inside the rim: the key heard now, if not the song's (long tick = tonic)" },
        { Icon::none, "LAYOUT AND CENTRE" },
        { Icon::spiralLine, "The spiral: one turn per octave, low notes at the centre, high at the rim" },
        { Icon::readout, "Centre: the key and chord heard now" },
        { Icon::driftArc, "Arc over the centre: tuning of the strongest note, +-50 cents" },
        { Icon::none, "TUNE MODE" },
        { Icon::target, "Amber slice: the target note (click a note to set it)" },
        { Icon::cents, "Dots by tuning: green within 3 cents, amber within 12, red beyond" },
    };

    const auto bounds = getLocalBounds().toFloat().reduced(12.0f);
    const int columns = bounds.getWidth() >= 680.0f ? 2 : 1;
    constexpr int count = static_cast<int>(std::size(rows));
    const int perColumn = (count + columns - 1) / columns;
    const float rowH = juce::jlimit(16.0f, 30.0f, (bounds.getHeight() - 56.0f) / static_cast<float>(perColumn));
    const float textH = juce::jmin(13.0f, rowH * 0.62f);
    const float panelW = juce::jmin(bounds.getWidth(), columns == 2 ? 900.0f : 470.0f);
    const float panelH = juce::jmin(bounds.getHeight(), 48.0f + rowH * static_cast<float>(perColumn));
    auto panel = juce::Rectangle<float>(panelW, panelH).withCentre(bounds.getCentre());

    g.setColour(theme::desk.withAlpha(0.96f));
    g.fillRoundedRectangle(panel, 10.0f);
    g.setColour(theme::line);
    g.drawRoundedRectangle(panel, 10.0f, 1.0f);
    auto inner = panel.reduced(16.0f, 12.0f);
    auto title = inner.removeFromTop(24.0f);
    g.setColour(theme::ink);
    g.setFont(theme::font(15.0f, true));
    g.drawText("Spiral legend", title, juce::Justification::centredLeft);
    g.setColour(theme::mute);
    g.setFont(theme::font(11.0f));
    g.drawText("click anywhere to close", title, juce::Justification::centredRight);
    inner.removeFromTop(6.0f);

    const float columnW = (inner.getWidth() - (columns - 1) * 20.0f) / static_cast<float>(columns);
    const float s = juce::jmin(18.0f, rowH - 2.0f); // icon size
    const auto c4 = pitchColour(0, 1.0f, 1.0f);
    for (int i = 0; i < count; ++i)
    {
        const int col = i / perColumn, row = i % perColumn;
        const auto r = juce::Rectangle<float>(inner.getX() + static_cast<float>(col) * (columnW + 20.0f), inner.getY() + static_cast<float>(row) * rowH, columnW, rowH);
        const auto& entry = rows[i];
        if (entry.icon == Icon::none)
        {
            g.setColour(theme::amber);
            g.setFont(theme::font(juce::jmin(11.0f, textH), true));
            g.drawText(entry.text, r.withTrimmedTop(rowH * 0.25f), juce::Justification::centredLeft);
            continue;
        }
        const auto box = juce::Rectangle<float>(s, s).withCentre({ r.getX() + 14.0f, r.getCentreY() });
        const auto p = box.getCentre();
        switch (entry.icon)
        {
            case Icon::dot:
                g.setColour(c4.withAlpha(0.2f));
                g.fillEllipse(box);
                g.setColour(c4);
                g.fillEllipse(box.reduced(s * 0.25f));
                break;
            case Icon::outOfKey:
                g.setColour(pitchColour(10, 1.0f, 1.0f));
                g.fillEllipse(box.reduced(s * 0.3f));
                g.setColour(theme::red);
                g.drawEllipse(box.reduced(s * 0.1f), 1.6f);
                break;
            case Icon::faint:
            {
                g.setColour(c4);
                g.fillEllipse(box.reduced(s * 0.3f));
                juce::Path ring, dashed;
                ring.addEllipse(box.reduced(1.0f));
                const float dashes[] = { 2.5f, 2.0f };
                juce::PathStrokeType(1.3f).createDashedStroke(dashed, ring, dashes, 2);
                g.setColour(theme::amber);
                g.fillPath(dashed);
                break;
            }
            case Icon::harmonic:
                g.setColour(c4.withAlpha(0.6f));
                g.drawEllipse(box.reduced(s * 0.25f), 1.2f);
                break;
            case Icon::wedge:
            {
                juce::Path wedge;
                wedge.addPieSegment(box.expanded(4.0f).translated(0.0f, 6.0f), -0.45f, 0.45f, 0.2f);
                g.setColour(theme::keyColour(0).withAlpha(0.45f));
                g.fillPath(wedge);
                break;
            }
            case Icon::tonicLabel:
            case Icon::otherLabel:
            case Icon::characteristic:
            {
                const bool tonic = entry.icon == Icon::tonicLabel;
                g.setColour(tonic ? theme::amber : (entry.icon == Icon::otherLabel ? theme::mute.withAlpha(0.6f) : theme::ink));
                g.setFont(theme::font(tonic ? 13.0f : 12.0f, tonic));
                g.drawText(tonic ? "C" : (entry.icon == Icon::otherLabel ? "F#" : "B"), box.expanded(6.0f, 0.0f), juce::Justification::centred);
                if (entry.icon == Icon::characteristic)
                {
                    juce::Path ring, dashed;
                    ring.addEllipse(box.expanded(2.0f));
                    const float dashes[] = { 3.0f, 3.0f };
                    juce::PathStrokeType(1.2f).createDashedStroke(dashed, ring, dashes, 2);
                    g.setColour(theme::amber);
                    g.fillPath(dashed);
                }
                break;
            }
            case Icon::petal:
            case Icon::redPetal:
            {
                juce::Path arc;
                arc.addCentredArc(p.x, p.y + s, s, s, 0.0f, -0.55f, 0.55f, true);
                g.setColour(entry.icon == Icon::petal ? theme::live.withAlpha(0.8f) : theme::red.withAlpha(0.8f));
                g.strokePath(arc, juce::PathStrokeType(5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
                break;
            }
            case Icon::localTicks:
                g.setColour(theme::keyColour(7));
                g.drawLine(p.x - s * 0.35f, p.y - s * 0.5f, p.x - s * 0.35f, p.y + s * 0.5f, 3.5f);
                g.drawLine(p.x + s * 0.15f, p.y - s * 0.5f, p.x + s * 0.15f, p.y, 2.5f);
                g.drawLine(p.x + s * 0.5f, p.y - s * 0.5f, p.x + s * 0.5f, p.y, 2.5f);
                break;
            case Icon::spiralLine:
            {
                juce::Path spiral;
                for (float t = 0.0f; t <= 2.0f * twoPi; t += 0.15f)
                {
                    const float rr = s * 0.08f + s * 0.42f * t / (2.0f * twoPi);
                    const juce::Point<float> q { p.x + rr * std::sin(t), p.y - rr * std::cos(t) };
                    if (t == 0.0f)
                        spiral.startNewSubPath(q);
                    else
                        spiral.lineTo(q);
                }
                g.setColour(theme::line.brighter(0.6f));
                g.strokePath(spiral, juce::PathStrokeType(1.2f));
                break;
            }
            case Icon::readout:
                g.setColour(theme::keyColour(0));
                g.setFont(theme::font(10.0f, true));
                g.drawText(keyShortName(0), box.expanded(8.0f, 0.0f), juce::Justification::centred);
                break;
            case Icon::driftArc:
            {
                juce::Path track, fill;
                track.addCentredArc(p.x, p.y + s * 0.35f, s * 0.6f, s * 0.6f, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
                fill.addCentredArc(p.x, p.y + s * 0.35f, s * 0.6f, s * 0.6f, 0.0f, 0.0f, 0.7f, true);
                g.setColour(theme::line.brighter(0.3f));
                g.strokePath(track, juce::PathStrokeType(2.5f));
                g.setColour(theme::green);
                g.strokePath(fill, juce::PathStrokeType(2.5f));
                break;
            }
            case Icon::target:
            {
                juce::Path wedge;
                wedge.addPieSegment(box.expanded(4.0f).translated(0.0f, 6.0f), -0.45f, 0.45f, 0.2f);
                g.setColour(theme::amber.withAlpha(0.2f));
                g.fillPath(wedge);
                g.setColour(theme::amber.withAlpha(0.8f));
                g.strokePath(wedge, juce::PathStrokeType(1.3f));
                break;
            }
            case Icon::cents:
            {
                const float d = s * 0.42f;
                g.setColour(theme::green);
                g.fillEllipse(juce::Rectangle<float>(d, d).withCentre({ p.x - s * 0.55f, p.y }));
                g.setColour(theme::amber);
                g.fillEllipse(juce::Rectangle<float>(d, d).withCentre(p));
                g.setColour(theme::red);
                g.fillEllipse(juce::Rectangle<float>(d, d).withCentre({ p.x + s * 0.55f, p.y }));
                break;
            }
            case Icon::none:
                break;
        }
        g.setColour(theme::ink.withAlpha(0.9f));
        g.setFont(theme::font(textH));
        g.drawFittedText(entry.text, r.withTrimmedLeft(34.0f).toNearestInt(), juce::Justification::centredLeft, 2, 0.85f);
    }
}

void SpiralView::paintDriftRing(juce::Graphics& g, juce::Point<float> centre, float radius)
{
    // +-50 cents over the top half of a ring round the centre readout, for the strongest fundamental (YIN).
    const float r = radius * 0.34f;
    juce::Path track;
    track.addCentredArc(centre.x, centre.y, r, r, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
    g.setColour(theme::line);
    g.strokePath(track, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(theme::mute.withAlpha(0.8f));
    g.drawLine(centre.x, centre.y - r - 5.0f, centre.x, centre.y - r + 5.0f, 1.2f);
    if (! tunerValid)
        return;
    const float a = juce::jlimit(-50.0f, 50.0f, tunerCents) / 50.0f * juce::MathConstants<float>::halfPi;
    const auto colour = centsColour(tunerCents);
    juce::Path fill;
    fill.addCentredArc(centre.x, centre.y, r, r, 0.0f, 0.0f, a, true);
    g.setColour(colour.withAlpha(0.8f));
    g.strokePath(fill, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.fillEllipse(juce::Rectangle<float>(9.0f, 9.0f).withCentre({ centre.x + r * std::sin(a), centre.y - r * std::cos(a) }));
    const int nearest = static_cast<int>(std::lround(tunerMidi));
    g.setFont(theme::mono(11.0f));
    g.drawText(noteName(nearest) + juce::String(nearest / 12 - 1) + " " + (tunerCents >= 0.0f ? "+" : "") + juce::String(juce::roundToInt(tunerCents)) + "c",
               juce::Rectangle<float>(90.0f, 14.0f).withCentre({ centre.x, centre.y - r - 14.0f }), juce::Justification::centred);
}

void SpiralView::paintTuner(juce::Graphics& g, juce::Point<float> centre, float radius)
{
    auto box = juce::Rectangle<float>(radius * 0.78f, radius * 0.62f).withCentre(centre);
    g.setColour(theme::desk.withAlpha(0.9f));
    g.fillRoundedRectangle(box, 10.0f);
    if (! tunerValid)
    {
        g.setColour(theme::mute);
        g.setFont(theme::font(16.0f));
        g.drawText("play one note", box, juce::Justification::centred);
        return;
    }
    // Reference: the target note nearest to what is played, else the nearest note.
    int reference = static_cast<int>(std::lround(tunerMidi));
    if (settings.target >= 0)
    {
        const float base = std::floor((tunerMidi - static_cast<float>(settings.target)) / 12.0f + 0.5f) * 12.0f + static_cast<float>(settings.target);
        reference = static_cast<int>(base);
    }
    const float cents = (tunerMidi - static_cast<float>(reference)) * 100.0f;
    const auto colour = centsColour(cents);
    const int written = reference + settings.transpose;

    auto inner = box.reduced(10.0f);
    g.setColour(theme::ink);
    g.setFont(theme::font(juce::jlimit(18.0f, 54.0f, radius * 0.16f), true));
    g.drawText(noteName(written) + juce::String(static_cast<int>(std::floor(written / 12.0)) - 1), inner.removeFromTop(inner.getHeight() * 0.38f),
               juce::Justification::centred);
    g.setColour(colour);
    g.setFont(theme::mono(juce::jlimit(12.0f, 22.0f, radius * 0.07f), true));
    g.drawText((cents >= 0.0f ? "+" : "") + juce::String(cents, 1) + " c", inner.removeFromTop(inner.getHeight() * 0.3f), juce::Justification::centred);

    // Zoomed ruler: 7 semitones centred on the reference, the needle where the note is.
    auto ruler = inner.reduced(inner.getWidth() * 0.04f, 2.0f);
    const float semitoneW = ruler.getWidth() / 7.0f;
    const float midY = ruler.getY() + ruler.getHeight() * 0.35f;
    g.setColour(theme::line);
    g.fillRoundedRectangle(juce::Rectangle<float>(ruler.getX(), midY - 1.5f, ruler.getWidth(), 3.0f), 1.5f);
    g.setFont(theme::font(juce::jlimit(9.0f, 12.0f, semitoneW * 0.28f)));
    for (int k = -3; k <= 3; ++k)
    {
        const float x = ruler.getCentreX() + static_cast<float>(k) * semitoneW;
        const bool centreTick = k == 0;
        g.setColour(centreTick ? theme::ink : theme::mute);
        g.fillRect(juce::Rectangle<float>(centreTick ? 2.0f : 1.0f, centreTick ? 14.0f : 9.0f).withCentre({ x, midY }));
        // Quarter-tone ticks between semitones.
        if (k < 3)
            g.fillRect(juce::Rectangle<float>(1.0f, 4.0f).withCentre({ x + semitoneW * 0.5f, midY }));
        g.drawText(noteName(written + k), juce::Rectangle<float>(semitoneW, 14.0f).withCentre({ x, midY + 14.0f }), juce::Justification::centred);
    }
    const float offset = juce::jlimit(-3.5f, 3.5f, tunerMidi - static_cast<float>(reference));
    const float x = ruler.getCentreX() + offset * semitoneW;
    g.setColour(colour);
    g.fillRoundedRectangle(juce::Rectangle<float>(5.0f, 20.0f).withCentre({ x, midY }), 2.0f);
}
