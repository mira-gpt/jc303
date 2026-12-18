"""Read a single local DJ phrase. Only the editor writes the destination slot."""
import asyncio
from dataclasses import replace
import os
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'pygdo'))
from gdo.audio.dj_access import control_gid
from gdo.audio.method.fur import request
from gdo.audio.mixxx_melody import MelodyError, MelodyPhrase, current_melody
from gdo.audio.mixxx_socket import mixxx_request


def furnace_phrase(reply, channel):
    match = re.fullmatch(r'ok channel=(\d+) order=(\d+) row=0 notes=([0-9 -]+)', reply)
    if not match or int(match[1]) != channel:
        raise ValueError('Furnace unavailable')
    notes = tuple(None if n == '-' else int(n) for n in match[3].split())
    if len(notes) != 64 or any(n is not None and not 0 <= n < 180 for n in notes):
        raise ValueError('Invalid phrase')
    # Furnace's octave origin differs, but acid_pattern centres by whole octaves.
    return int(match[2]), notes


def copy(source, number, slots=1):
    directory = Path(os.environ['JC303_PATTERN_DIR'])
    if source == 'furnace':
        path = Path(os.environ.get('FURNACE_CONTROL_DIR') or directory)
        if number == 0:
            status = request(b'status', path, control_gid())
            match = re.search(r'\bchannels=(\d+)\b', status)
            if not match or not 1 <= int(match[1]) <= 128:
                raise ValueError('No channels')
            return 'COUNT ' + match[1]
        if not re.fullmatch(r'[1-9][0-9]{0,2}(?:,[1-9][0-9]{0,2}){0,127}', str(number)):
            raise ValueError('Invalid channels')
        channels = sorted(set(map(int, str(number).split(','))))
        if channels[-1] > 128:
            raise ValueError('Invalid channel')
        if not 1 <= slots <= 8:
            raise ValueError('Invalid loop length')
        merged = [None] * (slots * 16)
        order = None
        gid = control_gid()
        for channel in channels:
            # Keep each socket reply below the 512-byte limit.
            for offset in range(0, len(merged), 64):
                command = 'melody64next' if offset else 'melody64'
                current, notes = furnace_phrase(request(f'{command} {channel}'.encode(), path, gid), channel)
                if order is not None and current != order:
                    return 'Order changed'
                order = current
                for i, note in enumerate(notes[:len(merged) - offset], offset):
                    if merged[i] is None:
                        merged[i] = note
        phrase = MelodyPhrase(channels[0], 0, '', tuple(merged), False)
    elif source == 'mixxx':
        path = Path(os.environ.get('MIXXX_LOCAL_SOCKET') or directory / 'mixxx.sock')
        if number == 0:
            decks = asyncio.run(mixxx_request('status', path)).get('decks')
            if not isinstance(decks, list) or not decks:
                raise ValueError('No decks')
            return f'COUNT {min(4, len(decks))}'
        phrase = asyncio.run(current_melody(path, number, completed_bar=True, bar_count=slots))
    else:
        raise ValueError('Invalid source')
    if not any(n is not None for n in phrase.steps):
        return 'No notes'
    if source == 'mixxx':
        held = next(n for n in reversed(phrase.steps) if n is not None)
        filled = []
        for index, note in enumerate(phrase.steps):
            if note is not None:
                held = note
            filled.append(held if index % 2 == 0 else None)
        phrase = replace(phrase, steps=tuple(filled))
    return 'OK ' + '|'.join(phrase.acid_rows())


if __name__ == '__main__':
    try:
        slots = int(sys.argv[3]) if len(sys.argv) > 3 else 1
        number = sys.argv[2] if sys.argv[1] == 'furnace' and sys.argv[2] != '0' else int(sys.argv[2])
        print(copy(sys.argv[1], number, slots))
    except MelodyError as error:
        print({'err_audio_mixxx_melody_choose_deck': 'Choose deck',
               'err_audio_mixxx_melody_missing': 'No analysis',
               'err_audio_mixxx_melody_invalid': 'Bad analysis',
               'err_audio_mixxx_melody_no_notes': 'No notes',
               'err_audio_mixxx_melody_wait_bar': 'Wait 1 bar' if slots == 1 else f'Need {slots} bars',
               'err_audio_mixxx_melody_deck': 'No track',
               'err_audio_mixxx_melody_grid': 'No beat grid'}.get(str(error), 'No Mixxx'))
    except (OSError, ValueError, KeyError):
        print('Unavailable')
