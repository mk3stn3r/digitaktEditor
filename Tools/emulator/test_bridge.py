# SPDX-License-Identifier: GPL-2.0-or-later
"""The bridge from the editor's side: starts it as the editor does, with
fake_digitakt.py for a firmware.

    DIGIEMU=<digiemu checkout> python -m unittest test_bridge.py
"""
import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))


class Bridge(unittest.TestCase):
    def setUp(self):
        self.home = tempfile.mkdtemp()
        server = socket.create_server(('127.0.0.1', 0))
        server.settimeout(30)
        self.proc = subprocess.Popen(
            [sys.executable, os.path.join(HERE, 'bridge.py'),
             '--digiemu', os.environ['DIGIEMU'], '--home', self.home,
             '--connect', str(server.getsockname()[1]), '--token', 'abc',
             '--headless'], env=dict(os.environ, DIGITAKT_FAKE='1'))
        self.sock, _ = server.accept()
        server.close()
        self.buf = b''
        self.midi, self.audio, self.states = bytearray(), bytearray(), []
        self.times = []

    def tearDown(self):
        self.sock.close()
        self.assertEqual(self.proc.wait(20), 0,
                         open(os.path.join(self.home, 'bridge.log')).read())

    def pump(self, seconds, until=lambda: False):
        end = time.time() + seconds
        while time.time() < end and not until():
            self.sock.settimeout(max(0.01, end - time.time()))
            try:
                part = self.sock.recv(65536)
            except TimeoutError:
                break
            if not part:
                break
            self.buf += part
            while len(self.buf) >= 5:
                n, = struct.unpack('<I', self.buf[1:5])
                if len(self.buf) < 5 + n:
                    break
                kind, data = self.buf[:1], self.buf[5:5 + n]
                self.buf = self.buf[5 + n:]
                if kind == b'H':
                    self.assertEqual(data, b'abc')
                elif kind == b'S':
                    self.states.append(json.loads(data)['state'])
                elif kind == b'M':
                    self.midi += data
                    self.times += [time.time()] * len(data)
                elif kind == b'A':
                    self.audio += data

    def send(self, kind, data=b''):
        self.sock.sendall(struct.pack('<cI', kind, len(data)) + data)

    def midi_out(self, data, delay=0.0):
        self.send(b'M', struct.pack('<I', int(delay * 1e6)) + data)

    def test_a_session(self):
        self.pump(30, lambda: 'running' in self.states)
        self.assertEqual(self.states, ['starting', 'running'])

        # A dump the size of a third of a pattern, at the speed of a cable.
        dump = b'\xf0' + bytes(i & 0x7F for i in range(5000)) + b'\xf7'
        t0 = time.time()
        self.midi_out(dump)
        self.pump(6, lambda: len(self.midi) >= len(dump))
        self.assertEqual(bytes(self.midi), dump)
        self.assertGreater(time.time() - t0, 1.4)

        # Notes keep their distance although they are sent at once.
        del self.midi[:], self.times[:]
        for i in range(20):
            self.midi_out(bytes([0x90, 60, i]), delay=0.02 * i)
        self.pump(2, lambda: len(self.midi) >= 60)
        self.assertEqual(self.midi[2::3], bytes(range(20)))
        at = self.times[2::3]
        gaps = [b - a for a, b in zip(at, at[1:])]
        self.assertAlmostEqual(at[-1] - at[0], 0.38, delta=0.03)
        self.assertLess(max(gaps), 0.045)

        # Audio came all the while, about as much as time went by.
        del self.audio[:]
        t0 = time.time()
        self.pump(1.0)
        self.assertAlmostEqual(len(self.audio) / 4 / 48000,
                               time.time() - t0, delta=0.2)

        self.send(b'Q')
        self.pump(5, lambda: 'stopped' in self.states)
        self.assertEqual(self.states[-1], 'stopped')


if __name__ == '__main__':
    unittest.main()
