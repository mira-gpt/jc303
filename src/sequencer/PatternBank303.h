#pragma once

#include "AcidSequencer303.h"

namespace PatternBank303
{
    // Version 1: eight 16-step patterns, independent of compiler struct layout.
    constexpr char magic[] = "JC303P01";
    constexpr size_t headerSize = sizeof (magic) - 1;
    constexpr size_t fileSize = headerSize + 4 * SEQ303_STEP_MAX;
    static_assert (SEQ303_STEP_MAX == 128);

    inline juce::MemoryBlock encode (const AcidSequencer303& seq)
    {
        TrackData303 bank;
        seq.copyTrackData (bank);
        juce::MemoryOutputStream out;
        out.write (magic, headerSize);
        for (const auto& step : bank.step)
        {
            out.writeByte (static_cast<char> (step.note));
            out.writeByte (static_cast<char> (step.rest | (step.accent << 1) | (step.slide << 2)
                    | (step.tie << 3) | (step.mute << 4) | (step.hammer << 5) | (step.reverse << 6)));
            out.writeByte (static_cast<char> (step.voice.waveform));
            out.writeByte (static_cast<char> (step.voice.drive));
        }
        return out.getMemoryBlock();
    }

    inline bool load (AcidSequencer303& seq, const juce::MemoryBlock& bytes)
    {
        if (bytes.getSize() != fileSize || std::memcmp (bytes.getData(), magic, headerSize) != 0)
            return false;
        auto* p = static_cast<const uint8_t*> (bytes.getData()) + headerSize;
        TrackData303 bank;
        for (auto& step : bank.step)
        {
            if (p[0] > 127 || p[1] > 127 || p[2] > 2 || p[3] > 2) return false;
            step.note = p[0];
            step.rest = (p[1] & 1) != 0;
            step.accent = (p[1] & 2) != 0;
            step.slide = (p[1] & 4) != 0;
            step.tie = (p[1] & 8) != 0;
            step.mute = (p[1] & 16) != 0;
            step.hammer = (p[1] & 32) != 0;
            step.reverse = (p[1] & 64) != 0;
            step.voice.waveform = static_cast<PatternText303::Waveform> (p[2]);
            step.voice.drive = static_cast<PatternText303::Drive> (p[3]);
            p += 4;
        }
        seq.replacePatterns (bank);
        return true;
    }
}
