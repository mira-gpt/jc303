#pragma once

#include <array>
#include <optional>
#include <string_view>

namespace PatternText303
{
    inline constexpr int rest = -1;

    enum class Waveform { Panel, Saw, Square };
    enum class Drive { Panel, Off, On };

    struct Voice
    {
        Waveform waveform { Waveform::Panel };
        Drive drive { Drive::Panel };
    };

    struct Step
    {
        int note { rest };
        Voice voice {};
        bool accent { false };
        bool slide { false };
    };

    inline constexpr int stepsPerRow = 16;
    inline constexpr int rowCount = 8;
    inline constexpr int defaultLoopRows = 4;
    using Steps = std::array<Step, stepsPerRow>;

    // Same octave convention as the JC-303 editor: middle C is C3 (MIDI 60).
    inline std::optional<Steps> parse (std::string_view text)
    {
        Steps steps {};
        constexpr std::array<int, 7> pitches { 9, 11, 0, 2, 4, 5, 7 };
        std::size_t pos = 0, step = 0;
        int octave = 3;
        auto waveform = Waveform::Panel;
        bool usesDrive = false;
        for (; pos < text.size();)
        {
            char c = text[pos++];
            if (c == ' ' || c == '\t')
                continue;
            if (c == '-')
            {
                step = (step + 3) / 4 * 4;
                continue;
            }
            if (step == steps.size())
                return std::nullopt;
            if (c == '0')
            {
                ++step;
                continue;
            }
            if (c == 'X' || c == 'Y')
            {
                waveform = c == 'X' ? Waveform::Saw : Waveform::Square;
                if (pos == text.size())
                    return std::nullopt;
                c = text[pos++];
            }
            if (c < 'A' || c > 'G')
                return std::nullopt;
            int pitch = pitches[static_cast<std::size_t> (c - 'A')];
            if (pos < text.size() && text[pos] == '#')
            {
                ++pitch;
                ++pos;
            }
            if (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
                octave = text[pos++] - '0';
            const int midi = 24 + 12 * octave + pitch;
            if (midi > 127)
                return std::nullopt;
            auto& out = steps[step++];
            out.note = midi;
            out.voice.waveform = waveform;
            while (pos < text.size() && (text[pos] == '~' || text[pos] == '!' || text[pos] == '/'))
            {
                const auto flag = text[pos++];
                if (flag == '/')
                {
                    if (out.slide) return std::nullopt;
                    out.slide = true;
                }
                else if (flag == '~')
                {
                    if (out.voice.drive == Drive::On)
                        return std::nullopt;
                    out.voice.drive = Drive::On;
                    usesDrive = true;
                }
                else
                {
                    if (out.accent)
                        return std::nullopt;
                    out.accent = true;
                }
            }
        }
        if (step == 0)
            return std::nullopt;
        if (usesDrive)
            for (auto& out : steps)
                if (out.note != rest && out.voice.drive == Drive::Panel)
                    out.voice.drive = Drive::Off;
        return steps;
    }
}
