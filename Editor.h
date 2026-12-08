#pragma once

class PipedownEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
    using State = juce::AudioProcessorValueTreeState;
    using Rect = juce::Rectangle<float>;

    struct Palette
    {
        juce::Colour base, panel, face, line, text, muted, accent;
    };

    static Palette palette(bool light)
    {
        if (light)
            return { juce::Colour(0xffeee9e1), juce::Colour(0xfff9f6f0), juce::Colour(0xffe6ded2),
                     juce::Colour(0xffc4b9a9), juce::Colour(0xff251f19), juce::Colour(0xff60564a), juce::Colour(0xffa04317) };
        return { juce::Colour(0xff1c1b1b), juce::Colour(0xff141313), juce::Colour(0xff282624),
                 juce::Colour(0xff49423b), juce::Colour(0xfff4ece0), juce::Colour(0xffb1a79c), juce::Colour(0xffe9945b) };
    }

    class Knob final : public juce::Slider
    {
        void mouseDown(const juce::MouseEvent& event) override
        {
            if (!event.mods.isLeftButtonDown())
                return;
            last = event.position;
            position = valueToProportionOfLength(getValue());
            drag = std::make_unique<ScopedDragNotification>(*this);
        }



        void mouseDrag(const juce::MouseEvent& event) override
        {
            if (drag == nullptr)
                return;
            const auto movement = event.position - last;
            last = event.position;
            position = juce::jlimit(0.0, 1.0, position + (movement.x - movement.y)
                                               / (event.mods.isShiftDown() ? 1800.0 : 210.0));
            setValue(proportionOfLengthToValue(position), juce::sendNotificationSync);
        }

        void mouseUp(const juce::MouseEvent&) override { drag.reset(); }

        juce::Point<float> last;
        double position = 0.0;
        std::unique_ptr<ScopedDragNotification> drag;
    };

    class Style final : public juce::LookAndFeel_V4
    {
    public:
        Palette colours = palette(false);

        void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float position,
                              float start, float end, juce::Slider&) override
        {
            const Rect area { float(x), float(y), float(w), float(h) };
            const float radius = std::min(w, h) * 0.42f;
            const auto centre = area.getCentre();
            const float angle = start + position * (end - start);
            juce::Path track;
            track.addCentredArc(centre.x, centre.y, radius, radius, 0.0f, start, end, true);
            const juce::PathStrokeType pen(2.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            g.setColour(colours.line);
            g.strokePath(track, pen);
            juce::Path active;
            active.addCentredArc(centre.x, centre.y, radius, radius, 0.0f, start, angle, true);
            g.setColour(colours.accent);
            g.strokePath(active, pen);
            const auto disc = Rect(2.0f * radius, 2.0f * radius).withCentre(centre).reduced(6.5f);
            g.setGradientFill({ colours.face.brighter(0.13f), disc.getX(), disc.getY(),
                                colours.face, disc.getRight(), disc.getBottom(), false });
            g.fillEllipse(disc);
            g.setColour(colours.line);
            g.drawEllipse(disc, 0.9f);
            const auto direction = juce::Point<float>(std::sin(angle), -std::cos(angle));
            g.setColour(colours.text);
            g.drawLine({ centre + direction * (disc.getWidth() * 0.24f),
                         centre + direction * (disc.getWidth() * 0.41f) }, 2.0f);
        }

        void drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour&,
                                  bool hover, bool down) override
        {
            const auto area = button.getLocalBounds().toFloat().reduced(0.7f);
            g.setColour(button.getToggleState() ? colours.accent.withAlpha(0.15f)
                        : colours.face.brighter(down ? 0.25f : hover ? 0.12f : 0.0f));
            g.fillRoundedRectangle(area, 6.0f);
            g.setColour(button.getToggleState() ? colours.accent : colours.line);
            g.drawRoundedRectangle(area, 6.0f, 1.0f);
        }
    };

    class Icon final : public juce::Button
    {
    public:
        Icon(const juce::String& name, Style& appearance, bool isPower)
            : Button(name), style(appearance), power(isPower) {}

    private:
        void paintButton(juce::Graphics& g, bool hover, bool down) override
        {
            style.drawButtonBackground(g, *this, {}, hover, down);
            const auto c = getLocalBounds().toFloat().getCentre();
            g.setColour(getToggleState() ? style.colours.accent : style.colours.text);
            if (power)
            {
                juce::Path arc;
                arc.addCentredArc(c.x, c.y + 0.8f, 6.0f, 6.0f, 0.0f, 0.65f, 5.63f, true);
                g.strokePath(arc, juce::PathStrokeType(1.5f));
                g.drawVerticalLine(juce::roundToInt(c.x), c.y - 8.0f, c.y + 0.2f);
            }
            else
            {
                g.drawEllipse(Rect(8.0f, 8.0f).withCentre(c), 1.3f);
                for (int i = 0; i < 8; ++i)
                {
                    const auto a = i * juce::MathConstants<float>::pi / 4.0f;
                    const auto d = juce::Point<float>(std::cos(a), std::sin(a));
                    g.drawLine({ c + d * 6.0f, c + d * 8.0f }, 1.2f);
                }
            }
        }

        Style& style;
        bool power;
    };

    static juce::PropertiesFile::Options themeOptions()
    {
        juce::PropertiesFile::Options options;
        options.applicationName = "PIPEDOWN";
        options.filenameSuffix = ".settings";
        options.folderName = "polS Software";
        return options;
    }

public:
    PipedownEditor(juce::AudioProcessor& processor, State& parameters, const Spectrum& spectrumData,
                   std::atomic<bool>& analyzerEnabled,
                   const std::array<std::atomic<float>, 2>& outputMeters)
        : AudioProcessorEditor(processor), spectrum(spectrumData), analyzerActive(analyzerEnabled), meters(outputMeters),
          theme("Theme", style, false), power("Bypass", style, true)
    {
        setLookAndFeel(&style);
        const std::array<const char*, 6> ids { "tame", "focus", "sharpness", "speed", "out", "mix" };
        const std::array<const char*, 6> tips {
            "Increase resonance suppression. Double-click to reset. Shift-drag to fine-tune.",
            "Weight low mids at the left, the full spectrum at center, or highs at the right.",
            "Adjust the width and selectivity of spectral cuts.",
            "Adjust attack and release from gentle to fast.",
            "Adjust final output gain.",
            "Blend latency-aligned dry and processed audio."
        };
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            auto& knob = knobs[i];
            knob.setName(names[i]);
            knob.setSliderStyle(juce::Slider::RotaryVerticalDrag);
            knob.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            knob.setRotaryParameters(3.92f, 8.64f, true);
            knob.setTooltip(tips[i]);
            const auto* parameter = parameters.getParameter(ids[i]);
            knob.setDoubleClickReturnValue(true, parameter->convertFrom0to1(parameter->getDefaultValue()));
            addAndMakeVisible(knob);
            knob.onValueChange = [this] { repaint(); };
            knobLinks[i] = std::make_unique<State::SliderAttachment>(parameters, ids[i], knob);
        }

        frequency.setName("Frequency");
        frequency.setSliderStyle(juce::Slider::RotaryVerticalDrag);
        frequency.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        frequency.setRotaryParameters(3.92f, 8.64f, true);
        frequency.setTooltip("Set the center frequency for resonance detection, from 20 Hz to 20 kHz.");
        frequency.setDoubleClickReturnValue(true, parameters.getParameter("frequency")->getDefaultValue());
        frequency.onValueChange = [this] { repaint(); };
        addChildComponent(frequency);
        frequencyLink = std::make_unique<State::SliderAttachment>(parameters, "frequency", frequency);
        focusMode.setName("Focus Mode");
        focusMode.addItem("Focus", 1);
        focusMode.addItem("Frequency", 2);
        focusMode.setTooltip("Choose broad Focus weighting or target a frequency.");
        focusMode.onChange = [this] { updateFocusMode(); };
        addAndMakeVisible(focusMode);
        focusModeLink = std::make_unique<State::ComboBoxAttachment>(parameters, "focusMode", focusMode);
        updateFocusMode();

        quality.addItem("Live", 1);
        quality.addItem("Studio", 2);
        quality.setTooltip("Live uses a shorter window. Studio uses a longer, higher-resolution window.");
        autoGain.setTooltip("Apply slow, limited loudness compensation.");
        delta.setTooltip("Listen to the latency-aligned signal removed by Tame.");
        power.setTooltip("Bypass processing while keeping settings and latency compensation.");
        theme.setTooltip("Switch between light and dark appearance.");
        juce::PropertiesFile settings(themeOptions());
        theme.setToggleState(settings.getBoolValue("light", false), juce::dontSendNotification);
        theme.setClickingTogglesState(true);
        theme.onClick = [this]
        {
            juce::PropertiesFile local(themeOptions());
            local.setValue("light", theme.getToggleState());
            local.saveIfNeeded();
            applyTheme();
        };
        power.onStateChange = [this] { updateBypass(); };
        for (auto* button : std::array<juce::Button*, 4> { &delta, &autoGain, &theme, &power })
        {
            button->setClickingTogglesState(true);
            addAndMakeVisible(button);
        }
        addAndMakeVisible(quality);
        qualityLink = std::make_unique<State::ComboBoxAttachment>(parameters, "quality", quality);
        deltaLink = std::make_unique<State::ButtonAttachment>(parameters, "delta", delta);
        autoLink = std::make_unique<State::ButtonAttachment>(parameters, "auto", autoGain);
        bypassLink = std::make_unique<State::ButtonAttachment>(parameters, "bypass", power);

        displayLevel.fill(-100.0f);
        applyTheme();
        setSize(728, 493);
        setResizable(true, true);
        setResizeLimits(580, 414, 1240, 780);
        updateBypass();
        analyzerActive.store(!lastBypass, std::memory_order_relaxed);
        startTimerHz(30);
    }

    ~PipedownEditor() override
    {
        stopTimer();
        analyzerActive.store(false, std::memory_order_relaxed);
        setLookAndFeel(nullptr);
    }

    void resized() override
    {
        const int width = getWidth();
        const int height = getHeight();
        power.setBounds(width - 51, 19, 30, 29);
        theme.setBounds(width - 88, 19, 30, 29);
        quality.setBounds(width - 184, 19, 86, 29);
        const int footer = height - 113;
        graph = juce::Rectangle<int>(20, 66, width - 40, footer - 184);
        for (int i = 0; i < 4; ++i)
        {
            const int centre = 20 + (width - 40) * (2 * i + 1) / 8;
            const int top = graph.getBottom() + 6;
            knobs[i].setBounds(centre - 44, top, 88, 76);
            labels[i] = { centre - 60, top + 76, 120, 34 };
        }
        frequency.setBounds(knobs[1].getBounds());
        focusMode.setBounds(labels[1].getCentreX() - 54, labels[1].getY(), 108, 19);

        const int bottom = footer + 13;
        delta.setBounds(23, bottom + 10, 99, 26);
        autoGain.setBounds(23, bottom + 42, 99, 26);
        meterArea = { width - 187, bottom + 14, 16, 49 };
        for (int i = 4; i < 6; ++i)
        {
            const int centre = width - 115 + (i - 4) * 71;
            knobs[i].setBounds(centre - 31, bottom, 62, 51);
            labels[i] = { centre - 35, bottom + 51, 70, 33 };
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto c = style.colours;
        g.fillAll(c.base);
        g.setColour(c.text);
        auto title = juce::Font(juce::FontOptions("Bahnschrift", "SemiCondensed", 28.0f));
        title.setExtraKerningFactor(-0.018f);
        g.setFont(title);
        g.drawFittedText("PIPEDOWN", 20, 10, getWidth() - 215, 46,
                         juce::Justification::centredLeft, 1);
        paintGraph(g, c);
        g.setColour(c.line);
        g.drawHorizontalLine(getHeight() - 113, 20.0f, float(getWidth() - 20));
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            auto area = labels[i];
            g.setColour(c.text);
            g.setFont(juce::FontOptions(i < 4 ? 15.0f : 13.0f, juce::Font::bold));
            const auto nameArea = area.removeFromTop(19);
            if (i != 1)
                g.drawText(names[i], nameArea, juce::Justification::centred);
            g.setColour(c.muted);
            g.setFont(juce::FontOptions(12.0f));
            const auto value = knobs[i].getValue();
            const auto caption = i == 1 && frequency.isVisible()
                                      ? juce::String(juce::roundToInt(focusFrequency(float(frequency.getValue())))) + " Hz"
                                      : i == 4 ? juce::String(value, 1) + " dB"
                                      : juce::String(value * 100.0, 1).trimCharactersAtEnd("0").trimCharactersAtEnd(".") + "%";
            g.drawText(caption, area, juce::Justification::centredTop);
        }
        for (int ch = 0; ch < 2; ++ch)
        {
            auto bar = meterArea.toFloat().withWidth(6.0f).translated(ch * 9.0f, 0.0f);
            g.setColour(c.panel);
            g.fillRoundedRectangle(bar, 2.0f);
            const auto db = lastBypass ? -60.0f
                                       : juce::Decibels::gainToDecibels(meters[ch].load(std::memory_order_relaxed), -60.0f);
            const auto height = bar.getHeight() * juce::jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f);
            g.setColour(db >= 0.0f ? juce::Colour(0xffcf6757) : c.accent);
            g.fillRoundedRectangle(bar.removeFromBottom(height), 2.0f);
        }
        g.setFont(juce::FontOptions(9.0f));
        g.setColour(c.muted);
        for (const int db : { 0, -24, -48 })
        {
            const int y = meterArea.getY() - db * meterArea.getHeight() / 60;
            g.drawText(juce::String(db), meterArea.getX() - 25, y - 5, 20, 10,
                       juce::Justification::centredRight);
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        if (power.getToggleState())
        {
            juce::Graphics::ScopedSaveState restore(g);
            g.excludeClipRegion(power.getBounds());
            g.excludeClipRegion(theme.getBounds());
            g.fillAll(style.colours.base.withAlpha(0.50f));
        }
    }

private:
    void updateFocusMode()
    {
        const bool selected = focusMode.getSelectedId() == 2;
        frequency.setVisible(selected);
        knobs[1].setVisible(!selected);
        repaint();
    }

    void applyTheme()
    {
        style.colours = palette(theme.getToggleState());
        if (lastBypass)
        {
            auto& c = style.colours;
            for (auto* colour : { &c.base, &c.panel, &c.face, &c.line, &c.text, &c.muted, &c.accent })
                *colour = colour->withSaturation(0.0f);
        }
        const auto c = style.colours;
        for (auto* button : { &delta, &autoGain })
        {
            button->setColour(juce::TextButton::textColourOffId, c.text);
            button->setColour(juce::TextButton::textColourOnId, c.accent);
        }
        for (auto* menu : { &quality, &focusMode })
        {
            menu->setColour(juce::ComboBox::textColourId, c.text);
            menu->setColour(juce::ComboBox::backgroundColourId, c.face);
            menu->setColour(juce::ComboBox::outlineColourId, c.line);
            menu->setColour(juce::ComboBox::arrowColourId, c.muted);
        }
        style.setColour(juce::PopupMenu::backgroundColourId, c.face);
        style.setColour(juce::PopupMenu::textColourId, c.text);
        style.setColour(juce::PopupMenu::highlightedBackgroundColourId, c.accent);
        style.setColour(juce::PopupMenu::highlightedTextColourId, c.base);
        repaint();
    }

    void updateBypass()
    {
        if (lastBypass != power.getToggleState())
        {
            lastBypass = power.getToggleState();
            analyzerActive.store(!lastBypass, std::memory_order_relaxed);
            if (lastBypass)
            {
                displayLevel.fill(-100.0f);
                displayCut.fill(0.0f);
            }
            applyTheme();
        }
    }

    void timerCallback() override
    {
        updateBypass();
        if (lastBypass)
            return;
        for (int i = 0; i < graphPoints; ++i)
        {
            displayLevel[i] += 0.38f * (spectrum.level[i].load(std::memory_order_relaxed) - displayLevel[i]);
            displayCut[i] += 0.60f * (spectrum.reduction[i].load(std::memory_order_relaxed) - displayCut[i]);
        }
        repaint(graph);
        repaint(meterArea);
    }

    void paintGraph(juce::Graphics& g, const Palette& c) const
    {
        const auto bounds = graph.toFloat();
        g.setColour(c.panel);
        g.fillRoundedRectangle(bounds, 8.0f);
        g.setColour(c.line);
        g.drawRoundedRectangle(bounds.reduced(0.5f), 8.0f, 1.0f);
        if (lastBypass)
            return;
        const auto plot = bounds.withTrimmedLeft(13.0f).withTrimmedTop(18.0f)
                                .withTrimmedRight(42.0f).withTrimmedBottom(24.0f);
        const auto hzX = [plot](float hz) { return plot.getX() + plot.getWidth() * std::log10(hz / 20.0f) / 3.0f; };
        g.setFont(juce::FontOptions(11.0f));
        for (int db : { 0, 6, 12, 18, 24 })
        {
            const auto y = plot.getY() + plot.getHeight() * db / 24.0f;
            g.setColour(c.line.withAlpha(0.58f));
            g.drawHorizontalLine(juce::roundToInt(y), plot.getX(), plot.getRight());
            g.setColour(c.muted);
            g.drawText(db == 0 ? "0 dB" : "-" + juce::String(db),
                       Rect(plot.getRight() + 6.0f, y - 6.0f, 34.0f, 12.0f), juce::Justification::centredLeft);
        }
        for (const int hz : { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 })
        {
            const auto x = hzX(float(hz));
            g.setColour(c.line.withAlpha(0.58f));
            g.drawVerticalLine(juce::roundToInt(x), plot.getY(), plot.getBottom());
            g.setColour(c.muted);
            const auto label = hz < 1000 ? juce::String(hz) : juce::String(hz / 1000) + "k";
            g.drawText(label, Rect(x - 13.0f, plot.getBottom() + 5.0f, 26.0f, 13.0f), juce::Justification::centred);
        }

        juce::Path input, cut;
        for (int i = 0; i < graphPoints; ++i)
        {
            const auto x = plot.getX() + i * plot.getWidth() / (graphPoints - 1);
            const auto levelY = plot.getBottom() - plot.getHeight() * juce::jlimit(0.0f, 1.0f, (displayLevel[i] + 95.0f) / 95.0f);
            const auto cutY = plot.getY() + plot.getHeight() * juce::jlimit(0.0f, 1.0f, displayCut[i] / 24.0f);
            if (i == 0)
            {
                input.startNewSubPath(x, levelY);
                cut.startNewSubPath(x, cutY);
            }
            else
            {
                input.lineTo(x, levelY);
                cut.lineTo(x, cutY);
            }
        }
        auto fill = input;
        fill.lineTo(plot.getRight(), plot.getBottom());
        fill.lineTo(plot.getX(), plot.getBottom());
        fill.closeSubPath();
        g.setColour(c.muted.withAlpha(0.14f));
        g.fillPath(fill);
        g.setColour(c.muted.withAlpha(0.80f));
        g.strokePath(input, juce::PathStrokeType(1.2f));
        g.setColour(c.accent);
        g.strokePath(cut, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved));
    }

    const Spectrum& spectrum;
    std::atomic<bool>& analyzerActive;
    const std::array<std::atomic<float>, 2>& meters;
    const std::array<juce::String, 6> names { "Tame", "Focus", "Sharpness", "Speed", "Out", "Mix" };
    Style style;
    std::array<Knob, 6> knobs;
    Knob frequency;
    juce::ComboBox quality, focusMode;
    juce::TextButton delta { "Delta" }, autoGain { "Auto Gain" };
    Icon theme, power;
    juce::TooltipWindow tooltips { this, 650 };
    std::array<std::unique_ptr<State::SliderAttachment>, 6> knobLinks;
    std::unique_ptr<State::SliderAttachment> frequencyLink;
    std::unique_ptr<State::ComboBoxAttachment> qualityLink, focusModeLink;
    std::unique_ptr<State::ButtonAttachment> deltaLink, autoLink, bypassLink;
    std::array<juce::Rectangle<int>, 6> labels;
    juce::Rectangle<int> graph, meterArea;
    std::array<float, graphPoints> displayLevel {}, displayCut {};
    bool lastBypass = false;
};
