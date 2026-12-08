#include <juce_audio_processors/juce_audio_processors.h>
#include "SpectralEngine.h"
#include "Editor.h"

class PipedownProcessor final : public juce::AudioProcessor, private juce::Timer
{
    using State = juce::AudioProcessorValueTreeState;

public:
    PipedownProcessor()
        : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                          .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          state(*this, nullptr, "PipedownState", makeLayout())
    {
        const std::array<const char*, 12> ids {
            "tame", "focus", "sharpness", "speed", "mix", "out", "auto", "delta", "bypass", "quality",
            "focusMode", "frequency"
        };
        for (size_t i = 0; i < ids.size(); ++i)
            parameter[i] = state.getRawParameterValue(ids[i]);
        for (auto& bin : spectrum.level)
            bin.store(-120.0f, std::memory_order_relaxed);
        startTimerHz(30);
    }

    ~PipedownProcessor() override { stopTimer(); }

    void prepareToPlay(double sampleRate, int) override
    {
        const int rateOffset = sampleRate > 96000.0 ? 2 : sampleRate > 48000.0 ? 1 : 0;
        engines[0].prepare(sampleRate, 10 + rateOffset);
        engines[1].prepare(sampleRate, 12 + rateOffset);
        studioSamples.store(engines[1].latency());
        liveSamples.store(engines[0].latency());
        const auto quality = value(9) >= 0.5f;
        activeQuality.store(quality);
        setLatencySamples(engines[quality].latency());

        for (size_t i = 0; i < smooth.size(); ++i)
        {
            smooth[i].reset(sampleRate, 0.025);
            smooth[i].setCurrentAndTargetValue(value(i));
        }
        qualityFade.reset(sampleRate, 0.020);
        qualityFade.setCurrentAndTargetValue(quality ? 1.0f : 0.0f);
        bypassFade.reset(sampleRate, 0.012);
        bypassFade.setCurrentAndTargetValue(value(8));
        deltaFade.reset(sampleRate, 0.015);
        deltaFade.setCurrentAndTargetValue(value(7));
        autoFade.reset(sampleRate, 0.18);
        autoFade.setCurrentAndTargetValue(value(6));
        frequencyFade.reset(sampleRate, 0.025);
        frequencyFade.setCurrentAndTargetValue(value(10));
        frequencyCentre.reset(sampleRate, 0.025);
        frequencyCentre.setCurrentAndTargetValue(frequencyOctaves());
        powerCoefficient = float(1.0 - std::exp(-1.0 / (sampleRate * 0.36)));
        meterRelease = float(std::exp(-1.0 / (sampleRate * 0.19)));
        gainCoefficient = float(1.0 - std::exp(-1.0 / (sampleRate * 0.55)));
        dryPower = wetPower = 0.0f;
        autoLevel = 1.0f;
        meterEnvelope.fill(0.0f);
    }

    void releaseResources() override {}

    bool isBusesLayoutSupported(const BusesLayout& layout) const override
    {
        const auto output = layout.getMainOutputChannelSet();
        return (output == juce::AudioChannelSet::mono() || output == juce::AudioChannelSet::stereo())
                && layout.getMainInputChannelSet() == output;
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override { render(buffer, false); }
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override { render(buffer, true); }
    juce::AudioProcessorParameter* getBypassParameter() const override { return state.getParameter("bypass"); }

    const juce::String getName() const override { return "PIPEDOWN"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override
    {
        return new PipedownEditor(*this, state, spectrum, analyzerActive, meters);
    }

    void getStateInformation(juce::MemoryBlock& destination) override
    {
        if (auto xml = state.copyState().createXml())
            copyXmlToBinary(*xml, destination);
    }

    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size))
            if (xml->hasTagName(state.state.getType()))
                state.replaceState(juce::ValueTree::fromXml(*xml));
    }

private:
    static State::ParameterLayout makeLayout()
    {
        State::ParameterLayout layout;
        const auto percent = [&layout](const char* id, const char* name, float initial)
        {
            layout.add(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID { id, 1 }, name, juce::NormalisableRange<float> { 0.0f, 1.0f, 0.001f }, initial,
                juce::AudioParameterFloatAttributes().withLabel("%")
                    .withStringFromValueFunction([](float number, int) { return juce::String(number * 100.0f, 1); })
                    .withValueFromStringFunction([](const juce::String& number) { return number.getFloatValue() / 100.0f; })));
        };
        percent("tame", "Tame", 0.0f);
        percent("focus", "Focus", 0.5f);
        percent("sharpness", "Sharpness", 0.5f);
        percent("speed", "Speed", 0.5f);
        percent("mix", "Mix", 1.0f);
        layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "out", 1 }, "Out",
                        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
                        juce::AudioParameterFloatAttributes().withLabel("dB")));
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { "auto", 1 }, "Auto Gain", false));
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { "delta", 1 }, "Delta", false));
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { "bypass", 1 }, "Bypass", false));
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "quality", 1 }, "Quality",
                                                              juce::StringArray { "Live", "Studio" }, 0));
        layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "focusMode", 1 }, "Focus Mode",
                                                              juce::StringArray { "Focus", "Frequency" }, 0));
        layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "frequency", 1 }, "Frequency",
                        juce::NormalisableRange<float> { 0.0f, 1.0f, 0.0001f }, float(std::log10(50.0) / 3.0),
                        juce::AudioParameterFloatAttributes().withLabel("Hz")
                            .withStringFromValueFunction([](float position, int) { return juce::String(focusFrequency(position), 0); })
                            .withValueFromStringFunction([](const juce::String& hz)
                            {
                                return std::log10(juce::jlimit(20.0f, 20000.0f, hz.getFloatValue()) / 20.0f) / 3.0f;
                            })));
        return layout;
    }

    float value(size_t i) const { return parameter[i]->load(std::memory_order_relaxed); }
    float frequencyOctaves() const { return (3.0f * value(11) - std::log10(50.0f)) * 3.3219281f; }

    void timerCallback() override
    {
        const auto requested = value(9) >= 0.5f;
        const auto samples = requested ? studioSamples.load() : liveSamples.load();
        if (samples > 0 && requested != activeQuality.load())
        {
            activeQuality.store(requested);
            setLatencySamples(samples);
        }
    }

    void render(juce::AudioBuffer<float>& buffer, bool hostBypass)
    {
        const juce::ScopedNoDenormals noDenormals;
        const int channels = std::min(2, buffer.getNumChannels());
        if (channels == 0 || engines[0].latency() == 0)
            return;

        for (size_t i = 0; i < smooth.size(); ++i)
            smooth[i].setTargetValue(value(i));
        const bool bypassed = hostBypass || value(8) >= 0.5f;
        const bool showAnalyzer = !bypassed && analyzerActive.load(std::memory_order_relaxed);
        const int quality = activeQuality.load();
        qualityFade.setTargetValue(float(quality));
        bypassFade.setTargetValue(bypassed ? 1.0f : 0.0f);
        deltaFade.setTargetValue(value(7));
        autoFade.setTargetValue(value(6));
        frequencyFade.setTargetValue(value(10));
        frequencyCentre.setTargetValue(frequencyOctaves());

        auto data = buffer.getArrayOfWritePointers();
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            SpectralSettings settings { smooth[0].getNextValue(), smooth[1].getNextValue(),
                                        smooth[2].getNextValue(), smooth[3].getNextValue(),
                                        frequencyCentre.getNextValue(), frequencyFade.getNextValue() };
            const float mix = smooth[4].getNextValue();
            const float outGain = juce::Decibels::decibelsToGain(smooth[5].getNextValue());
            const float studio = qualityFade.getNextValue();
            const float bypassBlend = bypassFade.getNextValue();
            const float deltaBlend = deltaFade.getNextValue();
            const float autoBlend = autoFade.getNextValue();
            if (bypassBlend == 1.0f)
                settings.tame = 0.0f;
            SpectralEngine::Samples input {}, dry[2] {}, wet[2] {};

            for (int c = 0; c < channels; ++c)
                input[c] = std::isfinite(data[c][i]) ? juce::jlimit(-1.0e12f, 1.0e12f, data[c][i]) : 0.0f;

            // Keep both window histories warm so a quality change needs no allocation
            // or window startup, and blend the two tap positions during the switch.
            engines[0].tick(input, channels, settings, dry[0], wet[0], showAnalyzer && quality == 0 ? &spectrum : nullptr);
            engines[1].tick(input, channels, settings, dry[1], wet[1], showAnalyzer && quality == 1 ? &spectrum : nullptr);
            float before = 0.0f, after = 0.0f;
            for (int c = 0; c < channels; ++c)
            {
                dry[0][c] += studio * (dry[1][c] - dry[0][c]);
                wet[0][c] += studio * (wet[1][c] - wet[0][c]);
                if (settings.tame == 0.0f)
                    wet[0][c] = dry[0][c];
                before += dry[0][c] * dry[0][c];
                after += wet[0][c] * wet[0][c];
            }

            dryPower += powerCoefficient * (before - dryPower);
            wetPower += powerCoefficient * (after - wetPower);
            const float targetGain = settings.tame > 0.0f && dryPower > 1.0e-7f
                                   ? juce::jlimit(1.0f, 1.5848932f, std::sqrt(dryPower / std::max(wetPower, 1.0e-9f)))
                                   : 1.0f;
            autoLevel += gainCoefficient * (targetGain - autoLevel);
            const float makeup = 1.0f + autoBlend * (autoLevel - 1.0f);
            for (int c = 0; c < channels; ++c)
            {
                const auto drySample = dry[0][c];
                const auto wetSample = wet[0][c];
                const float normal = (drySample + mix * (makeup * wetSample - drySample)) * outGain;
                const float monitored = normal + deltaBlend * ((drySample - wetSample) - normal);
                const float result = monitored + bypassBlend * (drySample - monitored);
                data[c][i] = result;
                meterEnvelope[c] = std::max(std::abs(result), meterEnvelope[c] * meterRelease);
            }
        }
        for (int c = 0; c < 2; ++c)
            meters[c].store(meterEnvelope[std::min(c, channels - 1)], std::memory_order_relaxed);
    }

    State state;
    std::array<const std::atomic<float>*, 12> parameter {};
    std::array<juce::LinearSmoothedValue<float>, 6> smooth;
    juce::LinearSmoothedValue<float> qualityFade, bypassFade, deltaFade, autoFade;
    juce::LinearSmoothedValue<float> frequencyCentre, frequencyFade;
    std::array<SpectralEngine, 2> engines;
    Spectrum spectrum;
    std::atomic<bool> analyzerActive { false };
    std::array<std::atomic<float>, 2> meters {};
    std::array<float, 2> meterEnvelope {};
    std::atomic<int> liveSamples { 0 }, studioSamples { 0 };
    std::atomic<bool> activeQuality { false };
    float dryPower = 0.0f, wetPower = 0.0f, autoLevel = 1.0f;
    float powerCoefficient = 0.0f, gainCoefficient = 0.0f, meterRelease = 0.0f;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PipedownProcessor(); }
