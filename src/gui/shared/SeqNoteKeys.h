#pragma once

#include <array>
#include <cstddef>

namespace SeqNoteKeys
{
    inline constexpr std::array<int, 22> keys {
        'Y', 'X', 'C', 'V', 'B', 'N', 'M', ',', '.', '-',
        'Q', 'W', 'E', 'R', 'T', 'Z', 'U', 'I', 'O', 'P', 0xdc, '+'
    };

    constexpr int offset (std::size_t index)
    {
        constexpr int scale[] { 0, 2, 4, 5, 7, 9, 11 };
        const auto degree = index < 10 ? index : index - 3;
        return static_cast<int> (degree / 7) * 12 + scale[degree % 7];
    }

    constexpr int cycle (int note, int direction)
    {
        if (direction < 0)
            return note >= 36 ? note - 12 : 127 - (127 - note) % 12;
        return note + 12 <= 127 ? note + 12 : 24 + note % 12;
    }
}
