#pragma once

#include <atomic>
#include <cstdint>

class MidiInputStatus303
{
public:
    struct Lights
    {
        bool clock, start, downbeat;
        bool operator== (const Lights& other) const
        {
            return clock == other.clock && start == other.start && downbeat == other.downbeat;
        }
    };

    static constexpr std::uint8_t clockByte = 0xf8, startByte = 0xfa, stopByte = 0xfc;

    void reset() noexcept
    {
        clocksRemaining = 0;
        beatStart = -1;
        bpm.store (0, std::memory_order_relaxed);
        lastClock.store (never, std::memory_order_relaxed);
        lastStart.store (never, std::memory_order_relaxed);
        lastDownbeat.store (never, std::memory_order_relaxed);
    }

    // Measure a full quarter note, not a single jittery MIDI interval.
    void clockSample (std::int64_t sample, double rate) noexcept
    {
        if (beatStart < 0 || sample - previousSample > rate * 0.25)
        {
            beatStart = sample;
            pulses = 0;
            bpm.store (0, std::memory_order_relaxed);
        }
        else if (++pulses == 24)
        {
            const auto elapsed = sample - beatStart;
            const double value = elapsed > 0 ? rate * 60.0 / elapsed : 0.0;
            bpm.store (value >= 19.5 && value <= 401.0 ? static_cast<float> (value) : 0.f,
                       std::memory_order_relaxed);
            beatStart = sample;
            pulses = 0;
        }
        previousSample = sample;
    }

    float tempo() const noexcept { return bpm.load (std::memory_order_relaxed); }

    // Audio thread only. The first clock after Start is beat zero.
    void receive (std::uint8_t byte, std::int64_t ms) noexcept
    {
        switch (byte)
        {
            case startByte:
                clocksRemaining = clocksPerBar + 1;
                lastStart.store (ms, std::memory_order_relaxed);
                lastDownbeat.store (ms, std::memory_order_relaxed);
                break;
            case stopByte:
                clocksRemaining = 0;
                break;
            case clockByte:
            {
                const auto previous = lastClock.load (std::memory_order_relaxed);
                const auto start = lastStart.load (std::memory_order_relaxed);
                if (! recent (previous, ms, clockTimeoutMs) && ! recent (start, ms, clockTimeoutMs))
                    clocksRemaining = 0;
                lastClock.store (ms, std::memory_order_relaxed);
                if (clocksRemaining > 0 && --clocksRemaining == 0)
                {
                    lastDownbeat.store (ms, std::memory_order_relaxed);
                    clocksRemaining = clocksPerBar;
                }
                break;
            }
        }
    }

    Lights lights (std::int64_t ms) const noexcept
    {
        return { recent (lastClock.load (std::memory_order_relaxed), ms, clockTimeoutMs),
                 recent (lastStart.load (std::memory_order_relaxed), ms, 600),
                 recent (lastDownbeat.load (std::memory_order_relaxed), ms, 200) };
    }

private:
    static constexpr int clocksPerBar = 96;
    static constexpr int clockTimeoutMs = 1000;
    static constexpr std::int64_t never = -1;

    static bool recent (std::int64_t then, std::int64_t now, int duration) noexcept
    {
        return then != never && now - then < duration;
    }

    int clocksRemaining = 0;
    int pulses = 0;
    std::int64_t beatStart = -1, previousSample = 0;
    std::atomic<float> bpm { 0 };
    std::atomic<std::int64_t> lastClock { never }, lastStart { never }, lastDownbeat { never };
};
