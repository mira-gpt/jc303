import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading
import unittest


class CopyMelodyTest(unittest.TestCase):
    @unittest.skipUnless(os.getenv('JC303_NATIVE_TEST'), 'set JC303_NATIVE_TEST to melody_import_test')
    def test_native_sockets(self):
        def native(source, reply, number=2, slots=1, mode=None):
            kind = socket.SOCK_SEQPACKET if source == 'furnace' else socket.SOCK_STREAM
            with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_UNIX, kind) as server:
                path = Path(tmp) / (source + '.sock')
                server.bind(str(path))
                path.chmod(0o600)
                server.listen()
                server.settimeout(3)
                env = dict(os.environ, JC303_PATTERN_DIR=tmp, DJ_CONTROL_GID='')
                for key in ('MIXXX_LOCAL_SOCKET', 'FURNACE_CONTROL_DIR'):
                    env.pop(key, None)
                cmd = [os.environ['JC303_NATIVE_TEST'], mode or source, str(number), str(slots)]
                with subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, text=True) as proc:
                    client, _ = server.accept()
                    with client:
                        request = client.recv(160)
                        client.sendall(reply.encode())
                    result = proc.communicate(timeout=3)[0].strip()
                    self.assertEqual(proc.returncode, 0)
                    return request, result

        for slots in (1, 4, 8):
            notes = [108, -1, 112, -1] * (slots * 4)
            cmd, result = native('furnace', 'ok ' + ' '.join(map(str, notes)), '1,4', slots)
            self.assertEqual(cmd, f'melodybank {slots} 1001'.encode())
            self.assertEqual(result, 'OK ' + '|'.join([' - '.join(['C1 0 E1 0'] * 4)] * slots))
        notes = [-1] * 14 + [108, 108, 108, -1, 108, 112] + [-1] * 12
        reply = 'ok ' + ' '.join(map(str, notes))
        plain = native('furnace', reply, '1,4', 2)[1]
        self.assertIn('C1 C1|C1 0 C1 E1', plain)
        self.assertNotIn('/', plain)
        gliding = native('furnace', reply, '1,4', 2, 'furnace-glide')[1]
        self.assertEqual(gliding, plain.replace('C1 C1|C1', 'C1/ C1/|C1'))
        with tempfile.TemporaryDirectory() as tmp:
            track = tmp + '/sample'
            deck = dict(deck=2, loaded=True, playing=True, track_bpm=120, path=track, position_us=19100000)
            reply = json.dumps(dict(v=1, ok=True, decks=[deck])) + '\n'
            notes = [dict(start_s=i/10, end_s=i/10+.16, midi_note=48+i%19) for i in range(3000)]
            for grid in ([], [100000 + i*510000 for i in range(41)]):
                Path(track + '.mixxx.json').write_text(json.dumps(dict(
                    version=1, notes=notes, bar_grid=dict(beat_timestamps_us=grid))))
                for slots in (1, 4, 8):
                    cmd, result = native('mixxx', reply, slots=slots)
                    self.assertEqual(cmd, b'melody 2\n')
                    self.assertEqual(result, self.run_source('mixxx', reply, slots=slots))

            deck['position_us'] = 20100000
            stale = dict(beat_timestamps_us=[i * 560000 for i in range(60)])
            Path(track + '.mixxx.json').write_text(json.dumps(dict(
                version=1, bar_grid=stale, notes=[
                    dict(start_s=20.16, end_s=20.27, midi_note=60),
                    dict(start_s=22, end_s=22.125, midi_note=64)])))
            def snapshot():
                return json.dumps(dict(ok=True, decks=[deck])) + '\n'
            self.assertTrue(native('mixxx', snapshot(), mode='next')[1].startswith('OK C1 '))
            deck['bar_grid'] = dict(beat_timestamps_us=[i * 500000 for i in range(4000)])
            self.assertTrue(native('mixxx', snapshot(), mode='next')[1].startswith('OK E1 '))
            deck['bar_grid']['beat_timestamps_us'][2] = 0
            self.assertEqual(native('mixxx', snapshot(), mode='next')[1], 'Bad analysis')

    def run_source(self, source, reply, number=2, slots=None):
        if slots is None:
            slots = 4 if source == 'furnace' else 1
        helper = Path(__file__).resolve().parents[1] / 'tools' / 'copy_melody.py'
        kind = socket.SOCK_SEQPACKET if source == 'furnace' else socket.SOCK_STREAM
        with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_UNIX, kind) as server:
            path = Path(tmp) / (source + '.sock')
            server.bind(str(path))
            path.chmod(0o600)
            server.listen()
            server.settimeout(4)
            requests = []

            def serve():
                for response in reply if isinstance(reply, list) else [reply]:
                    client, _ = server.accept()
                    with client:
                        requests.append(client.recv(64))
                        client.sendall(response.encode())

            thread = threading.Thread(target=serve)
            thread.start()
            env = dict(os.environ, JC303_PATTERN_DIR=tmp, DJ_CONTROL_GID='',
                       MIXXX_LOCAL_SOCKET='', FURNACE_CONTROL_DIR='')
            output = subprocess.check_output([sys.executable, '-I', '-B', helper, source, str(number), str(slots)],
                                             env=env, text=True, timeout=6)
            thread.join(5)
            if source == 'furnace':
                commands = ['melody64', 'melody64next'] if slots > 4 else ['melody64']
                expected = [f'{cmd} {i}'.encode() for i in sorted(map(int, str(number).split(',')))
                            for cmd in commands]
                self.assertEqual(requests, expected if number else [b'status'])
            else:
                self.assertEqual(requests, [b'watch_visuals\n' if number else b'status\n'])
            return output.strip()

    def test_tracker(self):
        self.assertEqual(self.run_source('furnace', 'ok channels=11 order=0', 0), 'COUNT 11')
        prefix = 'ok channel=2 order=0 row=0 notes='
        notes = ['-'] * 64
        self.assertEqual(self.run_source('furnace', prefix + ' '.join(notes)), 'No notes')
        notes[0], notes[16], notes[63] = '108', '112', '120'
        output = self.run_source('furnace', prefix + ' '.join(notes))
        rows = output.removeprefix('OK ').split('|')
        self.assertEqual(len(rows), 4)
        self.assertTrue(rows[0].startswith('C1 ') and rows[1].startswith('E1 '))
        self.assertEqual(rows[2], '0 0 0 0 - 0 0 0 0 - 0 0 0 0 - 0 0 0 0')
        self.assertTrue(rows[3].endswith(' C2'))
        self.assertEqual(self.run_source('furnace', prefix + '108'), 'Unavailable')

    def test_furnace_loop_length(self):
        prefix = 'ok channel=2 order=0 row=0 notes='
        def block(start):
            return prefix + ' '.join(str(start + i//16) if i%16 == 0 else '-' for i in range(64))
        for slots in range(1, 9):
            replies = [block(108)] if slots <= 4 else [block(108), block(112)]
            result = self.run_source('furnace', replies, slots=slots)
            rows = result.removeprefix('OK ').split('|')
            self.assertEqual([row.split()[0] for row in rows], 'C1 C#1 D1 D#1 E1 F1 F#1 G1'.split()[:slots])
        tail = prefix + ' '.join(['-'] * 63 + ['108'])
        self.assertEqual(self.run_source('furnace', tail, slots=3), 'No notes')
        self.assertEqual(self.run_source('furnace', [block(108), 'error command'], slots=8), 'Unavailable')
        self.assertEqual(self.run_source('furnace', [block(108), block(112).replace('order=0', 'order=1')],
                                         slots=5), 'Order changed')

    def test_merge(self):
        def part(channel, order, notes):
            return f'ok channel={channel} order={order} row=0 notes=' + ' '.join(
                notes.get(i, '-') for i in range(64))
        a = part(1, 0, {0: '108', 1: '115', 2: '107'})
        b = part(4, 0, {0: '110', 1: '106', 63: '112'})
        combined = part(2, 0, {0: '108', 1: '106', 2: '107', 63: '112'})
        self.assertEqual(self.run_source('furnace', [a, b], '4,1'),
                         self.run_source('furnace', combined))
        self.assertEqual(self.run_source('furnace', [a, part(4, 1, {})], '1,4'), 'Order changed')
        self.assertEqual(self.run_source('furnace', [a, 'error channel'], '1,4'), 'Unavailable')

    def test_deck(self):
        with tempfile.TemporaryDirectory() as tmp:
            track = tmp + '/sample'
            Path(track + '.mixxx.json').write_text(json.dumps({
                'version': 1, 'notes': [{'midi_note': 60, 'start_s': .5, 'end_s': .625}]}))
            deck = dict(deck=1, loaded=True, playing=True, track_bpm=120, position_us=2_250_000, path=track)
            def decks(*items):
                return json.dumps(dict(v=1, ok=True, decks=items)) + '\n'
            pair = decks(dict(deck, path=track + '-other'), dict(deck, deck=2))
            self.assertEqual(self.run_source('mixxx', pair),
                             'OK 0 0 0 0 - C1 0 0 0 - 0 0 0 0 - 0 0 0 0')
            Path(track + '.mixxx.json').write_text(json.dumps({
                'version': 1, 'notes': [
                    dict(midi_note=60, start_s=.5, end_s=.625),
                    dict(midi_note=64, start_s=1.5, end_s=1.625)]}))
            self.assertEqual(self.run_source('mixxx', pair),
                             'OK 0 0 0 0 - C1 0 0 0 - 0 0 0 0 - E1 0 0 0')
            Path(track + '.mixxx.json').write_text(json.dumps({
                'version': 1, 'notes': [
                    dict(midi_note=60, start_s=0, end_s=.125),
                    dict(midi_note=64, start_s=.125, end_s=.25)]}))
            self.assertEqual(self.run_source('mixxx', pair),
                             'OK C1 E1 0 0 - 0 0 0 0 - 0 0 0 0 - 0 0 0 0')
            Path(track + '.mixxx.json').write_text(json.dumps({'version': 1, 'notes': []}))
            self.assertEqual(self.run_source('mixxx', pair), 'No notes')
            self.assertEqual(self.run_source('mixxx', pair, 0), 'COUNT 2')
            early = decks(dict(deck, deck=2, position_us=1_999_999))
            self.assertEqual(self.run_source('mixxx', early), 'Wait 1 bar')

    def test_completed_loop(self):
        with tempfile.TemporaryDirectory() as tmp:
            track = tmp + '/sample'
            deck = dict(deck=2, loaded=True, playing=True, track_bpm=120, path=track)
            for grid in ([], [i * 510_000 + 100_000 for i in range(41)]):
                starts = grid[::4] if grid else list(range(0, 20_000_001, 2_000_000))
                notes = [dict(midi_note=60+i, start_s=t/1e6, end_s=t/1e6+.08)
                         for i, t in enumerate(starts)]
                Path(track + '.mixxx.json').write_text(json.dumps(dict(
                    version=1, notes=notes, bar_grid=dict(beat_timestamps_us=grid))))
                def copy_at(position, count):
                    state = dict(v=1, ok=True, decks=[dict(deck, position_us=position)])
                    return self.run_source('mixxx', json.dumps(state)+'\n', slots=count)
                self.assertEqual(copy_at(starts[4]-1, 4), 'Need 4 bars')
                for count in (2, 4, 8):
                    rows = copy_at(starts[9]+100_000, count).removeprefix('OK ').split('|')
                    for row in rows:
                        self.assertEqual(row.replace(' - ', ' ').split(), [row.split()[0]] + ['0'] * 15)
                    self.assertEqual([row.split()[0] for row in rows],
                                     'C#1 D1 D#1 E1 F1 F#1 G1 G#1'.split()[-count:])
