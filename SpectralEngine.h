#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <vector>

constexpr int graphPoints = 128;
inline float focusFrequency(float position) { return 20.0f * std::pow(1000.0f, position); }

struct Spectrum
{
    std::array<std::atomic<float>, graphPoints> level {};
    std::array<std::atomic<float>, graphPoints> reduction {};
};

struct SpectralSettings
{
    float tame = 0.0f, focus = 0.5f, sharpness = 0.5f, speed = 0.5f;
    float frequencyCentre = 0.0f, frequencyMix = 0.0f;
};

class SpectralEngine
{
public:
    void prepare(double rate, int order)
    {
        sampleRate = rate;
        size = 1 << order;
        hop = size / 4;
        bitReverse.resize(size);
        twiddles.resize(size / 2);
        bitReverse[0] = 0;
        for (int i = 1; i < size; ++i)
            bitReverse[i] = (bitReverse[i >> 1] >> 1) | ((i & 1) * (size / 2));
        for (int i = 0; i < size / 2; ++i)
            twiddles[i] = std::polar(1.0f, -juce::MathConstants<float>::twoPi * i / size);
        for (auto& buffer : input) buffer.assign(size, 0.0f);
        for (auto& buffer : output) buffer.assign(size, 0.0f);
        for (auto& buffer : transform) buffer.assign(size, {});
        window.resize(size);
        const auto bins = size / 2 + 1;
        level.resize(bins);
        excess.resize(bins);
        attenuation.assign(bins, 0.0f);
        prefix.resize(bins + 1);
        logFrequency.resize(bins);
        for (int i = 0; i < size; ++i)
            window[i] = std::sin(juce::MathConstants<float>::pi * (i + 0.5f) / size);
        dryWindow.resize(size);
        for (int i = 0; i < size; ++i)
            dryWindow[i] = 0.5f * window[i] * window[i];
        for (int k = 0; k < bins; ++k)
            logFrequency[k] = std::log2(std::max(20.0f, float(k * rate / size)) / 1000.0f);
        for (int i = 0; i < graphPoints; ++i)
        {
            const float upperHz = 20.0f * std::pow(1000.0f, (i + 0.5f) / (graphPoints - 1));
            graphBins[i] = upperHz <= rate * 0.51 ? std::min(bins - 1, juce::roundToInt(upperHz * size / rate)) : -1;
        }
        cursor = elapsed = 0;
    }

    int latency() const { return size; }

    using Samples = std::array<float, 2>;

    void tick(const Samples& source, int channels, const SpectralSettings& settings,
              Samples& dry, Samples& wet, Spectrum* view)
    {
        for (int c = 0; c < channels; ++c)
        {
            dry[c] = input[c][cursor];
            wet[c] = output[c][cursor];
            input[c][cursor] = source[c];
            output[c][cursor] = 0.0f;
        }

        cursor = (cursor + 1) & (size - 1);
        if (++elapsed == hop)
        {
            elapsed = 0;
            if (settings.tame > 0.0f || view != nullptr)
                processFrame(channels, settings, view);
            else
            {
                std::fill(attenuation.begin(), attenuation.end(), 0.0f);
                for (int c = 0; c < channels; ++c)
                    for (int i = 0; i < size; ++i)
                    {
                        const int at = (cursor + i) & (size - 1);
                        output[c][at] += dryWindow[i] * input[c][at];
                    }
            }
        }
    }

private:
    using Complex = std::complex<float>;

    void fft(std::vector<Complex>& bins, bool inverse) const
    {
        for (int i = 0; i < size; ++i)
            if (i < bitReverse[i])
                std::swap(bins[i], bins[bitReverse[i]]);

        for (int width = 2; width <= size; width *= 2)
        {
            const int half = width / 2;
            const int stride = size / width;
            for (int base = 0; base < size; base += width)
            {
                for (int j = 0; j < half; ++j)
                {
                    const auto rotation = twiddles[j * stride];
                    const auto odd = bins[base + j + half] * (inverse ? std::conj(rotation) : rotation);
                    const auto even = bins[base + j];
                    bins[base + j] = even + odd;
                    bins[base + j + half] = even - odd;
                }
            }
        }
    }

    static float focusWeight(float frequency, float focus)
    {
        const float offset = 2.0f * focus - 1.0f;
        const float centre = offset < 0.0f ? -2.5f : 3.0f;
        const float distance = (frequency - centre) * 0.60f;
        return 1.0f - std::abs(offset) * 0.94f * (1.0f - std::exp(-0.5f * distance * distance));
    }

    void processFrame(int channels, const SpectralSettings& settings, Spectrum* view)
    {
        for (int c = 0; c < channels; ++c)
        {
            for (int i = 0; i < size; ++i)
                transform[c][i] = input[c][(cursor + i) & (size - 1)] * window[i];
            fft(transform[c], false);
        }

        const int last = size / 2;
        float framePeak = -120.0f;
        prefix[0] = 0.0f;
        for (int k = 0; k <= last; ++k)
        {
            float power = 0.0f;
            for (int c = 0; c < channels; ++c)
            {
                power += std::norm(transform[c][k]);
            }
            const float scale = 3.14159265f / size;
            level[k] = juce::Decibels::gainToDecibels(power * scale * scale / channels, -240.0f) * 0.5f;
            prefix[k + 1] = prefix[k] + level[k];
            framePeak = std::max(framePeak, level[k]);
        }

        const float tame = settings.tame;
        const float maximum = tame <= 0.5f ? 12.0f * tame : 6.0f * std::exp2(4.0f * (tame - 0.5f));
        const float threshold = 14.0f - 8.0f * tame;
        const float frameSeconds = float(hop / sampleRate);
        const float attack = std::exp(-frameSeconds / (0.004f + 0.135f * std::pow(1.0f - settings.speed, 2.4f)));
        const float release = std::exp(-frameSeconds / (0.028f + 0.460f * std::pow(1.0f - settings.speed, 1.7f)));
        const float hzPerBin = float(sampleRate / size);
        excess.front() = excess.back() = 0.0f;
        for (int k = 1; k < last; ++k)
        {
            excess[k] = 0.0f;
            const auto frequency = k * hzPerBin;
            if (frequency < 20.0f || frequency > 20000.0f
                || level[k] < std::max(-92.0f, framePeak - 62.0f))
                continue;

            const int width = 5 + int(k * 0.12f);
            const int inner = std::max(2, width / 4);
            const int left = std::max(0, k - width);
            const int right = std::min(last, k + width);
            const int leftInner = std::max(left, k - inner);
            const int rightInner = std::min(right, k + inner);
            const int count = leftInner - left + right - rightInner;
            const float local = (prefix[leftInner] - prefix[left]
                               + prefix[right + 1] - prefix[rightInner + 1]) / std::max(1, count);

            // Bound the contrast against deep gaps between partials. Reduce processing
            // at the low end, where a dominant bin is often an instrument fundamental.
            const float prominence = level[k] - std::max(local, framePeak - 34.0f);
            const float lowFrequencyRatio = frequency / 470.0f;
            const float fundamentalProtection = juce::jlimit(0.077f, 1.0f, lowFrequencyRatio * lowFrequencyRatio);
            const float above = std::max(0.0f, prominence - threshold);
            const float knee = above * above / (above + 4.0f);
            excess[k] = std::min(maximum, knee * (0.22f + tame * 0.93f)) * fundamentalProtection;
        }

        // Extend detected peaks to nearby bins. High Sharpness limits the extension
        // to about one bin. Low Sharpness gives it a wider, frequency-scaled skirt.
        const float breadth = (1.0f - settings.sharpness) * (1.0f - settings.sharpness);
        const auto slope = [breadth, maximum](int bin)
        {
            return maximum / (1.0f + breadth * (4.0f + 0.075f * bin));
        };
        prefix[0] = 0.0f;
        for (int k = 1; k <= last; ++k)
            prefix[k] = std::max(excess[k], prefix[k - 1] - slope(k));

        float right = 0.0f;
        for (int k = last; k >= 0; --k)
        {
            right = std::max(excess[k], right - slope(k));
            excess[k] = std::max(prefix[k], right);
        }

        for (int k = 0; k <= last; ++k)
        {
            const float normalWeight = focusWeight(logFrequency[k], settings.focus);
            const float distance = (logFrequency[k] - settings.frequencyCentre) / 0.70f;
            const float frequencyWeight = std::exp(-0.5f * distance * distance);
            const float weight = normalWeight + settings.frequencyMix * (frequencyWeight - normalWeight);
            const float smoothed = k * hzPerBin >= 20.0f && k * hzPerBin <= 20000.0f
                                 ? excess[k] * weight : 0.0f;
            const float coefficient = smoothed > attenuation[k] ? attack : release;
            attenuation[k] = tame == 0.0f ? 0.0f
                           : std::min(maximum, smoothed + coefficient * (attenuation[k] - smoothed));
            if (attenuation[k] < 0.00001f)
                attenuation[k] = 0.0f;

            const auto gain = std::pow(10.0f, -attenuation[k] / 20.0f);
            for (int c = 0; c < channels; ++c)
            {
                transform[c][k] *= gain;
                if (k > 0 && k < last)
                    transform[c][size - k] = std::conj(transform[c][k]);
            }
        }

        for (int c = 0; c < channels; ++c)
        {
            fft(transform[c], true);
            for (int i = 0; i < size; ++i)
                output[c][(cursor + i) & (size - 1)] += (0.5f / size) * window[i] * transform[c][i].real();
        }

        if (view != nullptr)
        {
            int lower = 0;
            for (int i = 0; i < graphPoints; ++i)
            {
                const int upper = graphBins[i];
                float peak = -120.0f;
                float cut = 0.0f;
                for (int k = lower; k <= upper; ++k)
                {
                    peak = std::max(peak, level[k]);
                    cut = std::max(cut, attenuation[k]);
                }
                view->level[i].store(peak, std::memory_order_relaxed);
                view->reduction[i].store(cut, std::memory_order_relaxed);
                lower = std::max(lower, upper);
            }
        }
    }

    double sampleRate = 44100.0;
    int size = 0, hop = 0, elapsed = 0, cursor = 0;
    std::vector<int> bitReverse;
    std::array<int, graphPoints> graphBins {};
    std::vector<Complex> twiddles;
    std::array<std::vector<Complex>, 2> transform;
    std::array<std::vector<float>, 2> input, output;
    std::vector<float> window, dryWindow, level, excess, attenuation, prefix, logFrequency;
};
