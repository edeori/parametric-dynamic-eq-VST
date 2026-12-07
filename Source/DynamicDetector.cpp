#include "DynamicDetector.h"
#include <cmath>

namespace
{
float attackMilliseconds (float percent)
{
    const auto x = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;
    const auto squared = x * x;
    return 0.25f + 599.75f * squared * squared;
}

float releaseMilliseconds (float percent)
{
    constexpr float x[] { 0, 10, 25, 50, 70, 90, 100 };
    constexpr float y[] { 0, 0.002f, 0.05f, 0.16f, 0.36f, 0.91f, 1 };
    const auto p = juce::jlimit (0.0f, 100.0f, percent);
    int i = 1;
    while (p > x[i]) ++i;
    auto shape = juce::jmap (p, x[i - 1], x[i], y[i - 1], y[i]);
    if (shape > 0.7f) shape = 0.7f + (shape - 0.7f) * (13.0f / 3.0f);
    return 5.0f + 2495.0f * shape;
}
}

void DynamicDetector::prepare (double newSampleRate) noexcept
{
    sampleRate = juce::jmax (1.0, newSampleRate);
    preSmoothCoeff = (float) std::exp (-1.0 / (0.001 * preSmoothMs * sampleRate));
    reset();
    setParameters (settings);
}

void DynamicDetector::reset() noexcept
{
    currentPeak = previousPeak = 0.0f;
    windowPosition = 0;
    rmsSquaredAverage = 0.0f;
    envelope = 0.0f;
    currentReductionDb = 0.0f;
}

void DynamicDetector::setParameters (const Settings& newSettings) noexcept
{
    const auto window = newSettings.mbTiming
        ? juce::jmax (1, (int) std::ceil (0.5 * sampleRate / juce::jmax (20.0f, newSettings.lowHz))) : 0;
    if (window != windowSamples)
    {
        windowPosition = 0;
        previousPeak = currentPeak = 0.0f;
        rmsSquaredAverage = envelope * envelope;
        windowSamples = window;
    }
    settings = newSettings;
    const auto attackMs = settings.mbTiming ? attackMilliseconds (settings.attackPercent) : settings.attackMs;
    const auto releaseMs = settings.mbTiming ? releaseMilliseconds (settings.releasePercent) : settings.releaseMs;
    attack = std::exp (-1.0f / (0.001f * juce::jmax (0.01f, attackMs) * (float) sampleRate));
    release = std::exp (-1.0f / (0.001f * juce::jmax (1.0f, releaseMs) * (float) sampleRate));
}

void DynamicDetector::processSample (float bandpassMagnitude) noexcept
{
    float level;
    if (windowSamples > 0)
    {
        currentPeak = juce::jmax (currentPeak, std::abs (bandpassMagnitude));
        level = juce::jmax (currentPeak, previousPeak);
        if (++windowPosition == windowSamples)
        {
            previousPeak = currentPeak;
            currentPeak = 0.0f;
            windowPosition = 0;
        }
    }
    else
    {
        const auto squared = bandpassMagnitude * bandpassMagnitude;
        rmsSquaredAverage = preSmoothCoeff * rmsSquaredAverage + (1.0f - preSmoothCoeff) * squared;
        level = std::sqrt (rmsSquaredAverage);
    }
    const auto coefficient = level > envelope ? attack : release;
    envelope = coefficient * envelope + (1.0f - coefficient) * level;

    const auto levelDb = juce::Decibels::gainToDecibels (envelope, -120.0f);
    const auto overDb = levelDb - settings.thresholdDb;
    const auto ratio = juce::jmax (1.0f, settings.ratio);
    const auto kneeDb = juce::jmax (0.0f, settings.kneeDb);
    const auto slope = 1.0f - 1.0f / ratio;

    // Same quadratic soft-knee curve as CompressorBand::process: flat below the
    // knee, a smooth parabolic blend through it, plain Threshold/Ratio slope above.
    if (overDb <= -kneeDb * 0.5f)
        currentReductionDb = 0.0f;
    else if (overDb >= kneeDb * 0.5f)
        currentReductionDb = overDb * slope;
    else
    {
        const auto x = overDb + kneeDb * 0.5f;
        currentReductionDb = slope * (x * x) / (2.0f * juce::jmax (0.001f, kneeDb));
    }
}
