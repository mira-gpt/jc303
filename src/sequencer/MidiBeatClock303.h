#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

// Sample-domain PLL for the 24 PPQN MIDI clock. Absolute timestamps are
// supplied by the audio callback, not by the message thread.
class MidiBeatClock303
{
public:
    static constexpr int pulsesPerBeat = 24;
    static constexpr int ticksPerPulse = 4;
    static constexpr int ticksPerBeat = pulsesPerBeat * ticksPerPulse;

    void reset() noexcept { *this = {}; }
    bool ready() const noexcept { return period > 0.0; }
    double samplesPerTick() const noexcept { return period / ticksPerPulse; }
    int64_t pulse() const noexcept { return pulseIndex; }
    double sampleAt (double index) const noexcept { return phase + (index - pulseIndex) * period; }

    // Coast for half a beat at most. A MIDI Stop still takes effect immediately.
    static constexpr long maxInterval = pulsesPerBeat / 2;
    bool expired (double sample, double sampleRate) const noexcept
    {
        return last >= 0.0 && sample - last > (ready() ? (maxInterval + 0.5) * period : sampleRate * 0.25);
    }

    bool receive (double sample, double sampleRate) noexcept
    {
        if (last < 0.0)
        {
            last = phase = sample;
            return true;
        }

        const double delta = sample - last;
        const double minPeriod = sampleRate * 60.0 / (400.0 * pulsesPerBeat);
        const double maxPeriod = sampleRate * 60.0 / (20.0 * pulsesPerBeat);
        if (delta < minPeriod * 0.5 || (ready() && delta < period * 0.45))
            return false; // duplicate or implausibly early packet

        if (! ready())
        {
            period = std::clamp (delta, minPeriod, maxPeriod);
            phase = sample;
            ++pulseIndex;
        }
        else
        {
            // Count relative to the predicted phase, not the previous packet's jitter.
            const auto pulses = std::clamp (std::lround ((sample - phase) / period), 1L, maxInterval);
            const double predicted = sampleAt (static_cast<double> (pulseIndex + pulses));
            const double error = std::clamp (sample - predicted, -0.3 * period, 0.3 * period);
            phase = predicted + 0.16 * error;
            // Over half a beat, a late arrival lengthens one interval and
            // shortens the next; averaging the elapsed time cancels that error.
            elapsedSum += delta - intervals[intervalIndex];
            pulseSum += pulses - intervalPulses[intervalIndex];
            intervals[intervalIndex] = delta;
            intervalPulses[intervalIndex] = pulses;
            intervalIndex = (intervalIndex + 1) % intervals.size();
            const double target = pulseSum >= 3 ? elapsedSum / static_cast<double> (pulseSum) : period;
            period = std::clamp (period + 0.15 * (target - period) + 0.012 * error / pulses,
                    minPeriod, maxPeriod);
            pulseIndex += pulses;
        }
        last = sample;
        return true;
    }

private:
    double last = -1.0;
    double phase = 0.0;
    double period = 0.0;
    int64_t pulseIndex = 0;
    std::array<double, 12> intervals {};
    std::array<long, 12> intervalPulses {};
    std::size_t intervalIndex = 0;
    double elapsedSum = 0.0;
    long pulseSum = 0;
};
