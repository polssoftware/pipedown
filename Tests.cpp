#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "SpectralEngine.h"
#include <iostream>
#include <random>
#include <stdexcept>
#if JUCE_WINDOWS
 #define NOMINMAX
 #include <windows.h>
#endif

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
void require(bool condition, const char* description)
{
    if (!condition)
        throw std::runtime_error(description);
}

void set(juce::AudioProcessor& processor, const juce::String& id, float value)
{
    for (auto* parameter : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter))
            if (ranged->getParameterID() == id)
            {
                ranged->setValueNotifyingHost(ranged->convertTo0to1(value));
                return;
            }
    throw std::runtime_error("Missing parameter");
}

std::vector<float> signal(double rate)
{
    std::vector<float> data(size_t(rate * 0.9));
    std::mt19937 random(11);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    std::array<float, 12> pinkRows {};
    float pinkSum = 0.0f;
    double phase = 0.0;
    for (size_t i = 0; i < data.size(); ++i)
    {
        const double time = i / rate;
        const float white = noise(random);
        const auto changed = i ^ (i + 1);
        for (size_t row = 0; row < pinkRows.size() && (changed & (size_t(1) << row)) != 0; ++row)
        {
            pinkSum -= pinkRows[row];
            pinkRows[row] = noise(random);
            pinkSum += pinkRows[row];
        }
        const float pink = (pinkSum + white) / float(pinkRows.size() + 1);
        phase += 2.0 * juce::MathConstants<double>::pi * 20.0 * std::pow(1000.0, time / 0.9) / rate;
        data[i] = 0.2f * std::sin(float(time * 2.0 * 3140.0 * juce::MathConstants<double>::pi))
                + 0.08f * std::sin(float(time * 2.0 * 160.0 * juce::MathConstants<double>::pi))
                + 0.03f * white + 0.05f * pink + 0.02f * float(std::sin(phase));
    }
    return data;
}

enum class Pass { clean, nearUnity, wet, dry, delta, bypass, makeup };

std::vector<float> render(const std::vector<float>& input, double rate, int quality,
                          int channels, Pass pass, int& latency, float focus = 0.5f)
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    if (channels == 1)
    {
        auto layout = processor->getBusesLayout();
        layout.inputBuses.set(0, juce::AudioChannelSet::mono());
        layout.outputBuses.set(0, juce::AudioChannelSet::mono());
        require(processor->setBusesLayout(layout), "Mono layout rejected");
    }
    set(*processor, "quality", float(quality));
    set(*processor, "focus", focus);
    set(*processor, "tame", pass == Pass::clean ? 0.0f : pass == Pass::nearUnity ? 0.001f : 1.0f);
    set(*processor, "speed", 0.95f);
    set(*processor, "mix", pass == Pass::dry ? 0.0f : 1.0f);
    set(*processor, "delta", pass == Pass::delta ? 1.0f : 0.0f);
    set(*processor, "bypass", pass == Pass::bypass ? 1.0f : 0.0f);
    set(*processor, "auto", pass == Pass::makeup ? 1.0f : 0.0f);
    if (pass == Pass::delta || pass == Pass::bypass)
    {
        set(*processor, "out", 10.0f);
        set(*processor, "auto", 1.0f);
    }

    processor->prepareToPlay(rate, 511);
    latency = processor->getLatencySamples();
    std::vector<float> result(input.size());
    juce::MidiBuffer midi;
    for (size_t cursor = 0; cursor < input.size();)
    {
        const int size = int(std::min<size_t>(1 + (cursor * 7 + 230) % 511, input.size() - cursor));
        juce::AudioBuffer<float> block(channels, size);
        for (int i = 0; i < size; ++i)
        {
            block.setSample(0, i, input[cursor + i]);
            if (channels == 2)
                block.setSample(1, i, -0.5f * input[cursor + i]);
        }
        if (pass == Pass::bypass)
            processor->processBlockBypassed(block, midi);
        else
            processor->processBlock(block, midi);
        for (int i = 0; i < size; ++i)
        {
            const auto sample = block.getSample(0, i);
            require(std::isfinite(sample), "Non-finite output");
            if (channels == 2 && pass != Pass::bypass)
                require(std::abs(block.getSample(1, i) + 0.5f * sample) < 0.000002f, "Stereo balance changed");
            result[cursor + i] = sample;
        }
        cursor += size;
    }
    return result;
}

float tone(const std::vector<float>& input, double rate, float hz)
{
    std::complex<double> sum {};
    const auto count = input.size() / 3;
    for (size_t i = input.size() - count; i < input.size(); ++i)
        sum += double(input[i]) * std::polar(1.0, -2.0 * juce::MathConstants<double>::pi * hz * i / rate);
    return float(2.0 * std::abs(sum) / count);
}

void verifyReconstruction()
{
    SpectralEngine engine;
    engine.prepare(48000, 10);
    Spectrum spectrum;
    const auto input = signal(48000);
    for (size_t i = 0; i < input.size(); ++i)
    {
        SpectralEngine::Samples dry {}, wet {};
        engine.tick({ input[i], 0.0f }, 1, {}, dry, wet, &spectrum);
        require(std::abs(dry[0] - wet[0]) < 0.000003f, "Overlap-add residual at unity");
    }
}

float measureCut(float speed, float sharpness, float seconds, float probe, float focusHz = 0.0f)
{
    constexpr double rate = 48000.0;
    SpectralEngine engine;
    engine.prepare(rate, 12);
    Spectrum spectrum;
    std::minstd_rand random(7);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    SpectralSettings settings { 1.0f, 0.5f, sharpness, speed };
    if (focusHz > 0.0f)
    {
        settings.frequencyCentre = std::log2(focusHz / 1000.0f);
        settings.frequencyMix = 1.0f;
    }
    const auto samples = int(rate * seconds);
    for (int i = 0; i < samples; ++i)
    {
        const auto time = i / rate;
        const float source = 0.3f * float(std::sin(time * 2800.0 * juce::MathConstants<double>::twoPi))
                           + 0.042f * float(std::sin(time * 3030.0 * juce::MathConstants<double>::twoPi))
                           + 0.032f * noise(random);
        SpectralEngine::Samples dry {}, wet {};
        engine.tick({ source, 0.0f }, 1, settings, dry, wet, &spectrum);
    }
    const auto index = juce::roundToInt((graphPoints - 1) * std::log10(probe / 20.0f) / 3.0f);
    return spectrum.reduction[index].load();
}

void verifyAnalyzer()
{
    const auto slow = measureCut(0.0f, 0.5f, 0.065f, 2800.0f);
    const auto fast = measureCut(1.0f, 0.5f, 0.065f, 2800.0f);
    require(fast > slow + 3.0f && fast <= 24.0f, "Speed or gain-reduction display did not track the FFT cuts");
    const auto broad = measureCut(0.8f, 0.0f, 0.35f, 3030.0f);
    const auto narrow = measureCut(0.8f, 1.0f, 0.35f, 3030.0f);
    require(broad > narrow + 2.0f, "Low Sharpness did not widen the cut around a resonance");
    const auto matched = measureCut(0.8f, 0.6f, 0.35f, 2800.0f, 2800.0f);
    const auto offTarget = measureCut(0.8f, 0.6f, 0.35f, 2800.0f, 250.0f);
    require(matched > offTarget + 10.0f, "Frequency mode did not move the focus band");
    std::cout << "Analyzer fast/slow peak cut: " << fast << "/" << slow
              << " dB. Broad/narrow neighboring cut: " << broad << "/" << narrow << " dB.\n";
}

void verifyControls()
{
    const auto input = signal(48000);
    int delay = 0;
    const auto wet = render(input, 48000, 1, 2, Pass::wet, delay);
    const auto delta = render(input, 48000, 1, 2, Pass::delta, delay);
    const auto makeup = render(input, 48000, 1, 2, Pass::makeup, delay);
    const auto low = render(input, 48000, 1, 2, Pass::wet, delay, 0.0f);
    const auto high = render(input, 48000, 1, 2, Pass::wet, delay, 1.0f);
    for (size_t i = delay; i < input.size(); ++i)
        require(std::abs(wet[i] + delta[i] - input[i - delay]) < 0.000002f, "Delta failed to null against removed audio");
    const float dryPeak = tone(input, 48000, 3140.0f);
    const float wetPeak = tone(wet, 48000, 3140.0f);
    require(tone(makeup, 48000, 3140.0f) > wetPeak * 1.1f, "Auto Gain did not restore level");
    require(wetPeak < dryPeak * 0.45f, "Boosted resonance was not adequately reduced");
    require(tone(wet, 48000, 160.0f) > tone(input, 48000, 160.0f) * 0.65f, "Low fundamental over-attenuated");
    require(tone(high, 48000, 3140.0f) < tone(low, 48000, 3140.0f) * 0.8f, "Focus did not reweight suppression");
    std::cout << "Studio tone reduction at 3.14 kHz: " << 20.0f * std::log10(wetPeak / dryPeak) << " dB\n";

    std::unique_ptr<juce::AudioProcessor> first(createPluginFilter()), second(createPluginFilter());
    set(*first, "tame", 0.713f);
    set(*first, "quality", 1.0f);
    juce::MemoryBlock state;
    first->getStateInformation(state);
    second->setStateInformation(state.getData(), int(state.getSize()));
    second->prepareToPlay(48000, 128);
    require(second->getLatencySamples() == 4096, "State did not restore quality");
    std::unique_ptr<juce::AudioProcessorEditor> editor(second->createEditor());
    require(editor != nullptr && editor->getWidth() > 0, "Editor construction failed");
    const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
    require(image.isValid(), "Editor failed to render");
#if JUCE_WINDOWS
    for (const auto* name : { "Delta", "Auto Gain", "Bypass" })
    {
        juce::Button* button = nullptr;
        for (auto* child : editor->getChildren())
            if (auto* candidate = dynamic_cast<juce::Button*>(child))
                if (candidate->getButtonText() == name)
                    button = candidate;
        require(button != nullptr, "Toggle not found in editor");
        for (const bool enabled : { true, false })
        {
            button->triggerClick();
            MSG message {};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&message);
            require(button->getToggleState() == enabled, "Editor button failed to toggle");
            bool found = false;
            for (auto* parameter : second->getParameters())
                if (parameter->getName(40) == name)
                    found = (parameter->getValue() >= 0.5f) == enabled;
            require(found, "Editor toggle did not reach the audio parameter");
        }
    }
#endif
}

void verifyVst3(const juce::File& bundle)
{
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile(descriptions, bundle.getFullPathName());
    require(descriptions.size() == 1 && descriptions[0]->name == "PIPEDOWN", "VST3 scan failed");
    juce::String error;
    auto instance = format.createInstanceFromDescription(*descriptions[0], 48000, 256, error);
    if (instance == nullptr)
        throw std::runtime_error(error.toStdString());
    instance->prepareToPlay(48000, 256);
    require(instance->getLatencySamples() == 1024, "VST3 host received incorrect Live latency");
    juce::AudioBuffer<float> block(2, 256);
    juce::MidiBuffer midi;
    for (int i = 0; i < 10; ++i)
    {
        block.clear();
        if (i == 0)
            block.setSample(0, 14, 0.5f);
        instance->processBlock(block, midi);
        require(block.getSample(0, 14) == (i == 4 ? 0.5f : 0.0f), "Hosted impulse delay mismatch");
    }
    instance->releaseResources();
    std::cout << "Packaged VST3 scanned, loaded and rendered in a JUCE VST3 host.\n";
}

void verifyRecording(const juce::File& recording)
{
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader(wav.createReaderFor(recording.createInputStream().release(), true));
    require(reader != nullptr, "Could not read WAV fixture");
    const auto size = int(std::min(reader->lengthInSamples, juce::int64(reader->sampleRate * 12)));
    juce::AudioBuffer<float> buffer(1, size);
    require(reader->read(&buffer, 0, size, 0, true, false), "Could not decode WAV fixture");
    const auto* samples = buffer.getReadPointer(0);
    const std::vector<float> source(samples, samples + size);
    int delay = 0;
    const auto wet = render(source, reader->sampleRate, 0, 1, Pass::wet, delay);
    double difference = 0.0, energy = 0.0;
    for (int i = delay; i < size; ++i)
    {
        const double dry = source[i - delay];
        const double removed = dry - wet[i];
        difference += removed * removed;
        energy += dry * dry;
    }
    require(energy > 0.0 && difference < energy && difference > energy * 0.000001,
            "Real-audio cut was either negligible or unstable");
    std::cout << "Real-audio fixture " << recording.getFileName() << " removed RMS "
              << 10.0 * std::log10(difference / energy) << " dB relative to input.\n";
}
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    try
    {
        for (const double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            const auto input = signal(rate);
            for (int quality = 0; quality <= 1; ++quality)
                for (auto pass : { Pass::clean, Pass::dry, Pass::bypass })
                {
                    int latency = 0;
                    const auto actual = render(input, rate, quality, quality + 1, pass, latency);
                    const int expectedLatency = (quality == 0 ? 1024 : 4096) * (rate > 96000.0 ? 4 : rate > 48000.0 ? 2 : 1);
                    require(latency == expectedLatency, "Incorrect reported latency");
                    for (size_t i = 0; i < input.size(); ++i)
                    {
                        const auto expected = i < size_t(latency) ? 0.0f : input[i - latency];
                        require(std::abs(actual[i] - expected) < 0.000003f, "Dry or bypass signal did not null");
                    }
                }
        }
        verifyReconstruction();
        verifyControls();
        verifyAnalyzer();
        if (argc > 1)
            verifyVst3(juce::File(juce::String::fromUTF8(argv[1])));
        for (int i = 2; i < argc; ++i)
            verifyRecording(juce::File(juce::String::fromUTF8(argv[i])));
        std::cout << "Latency, variable blocks, mono/stereo, reconstruction, dry/bypass, Delta, Focus, state and editor checks passed.\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
