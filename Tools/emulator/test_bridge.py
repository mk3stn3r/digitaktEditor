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

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bridge                                           # noqa: E402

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
        rc = self.proc.wait(20)
        with open(os.path.join(self.home, 'bridge.log')) as log:
            self.assertEqual(rc, 0, log.read())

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

        # A dump the size of a sixth of a pattern, at eight times a cable's speed.
        dump = b'\xf0' + bytes(i & 0x7F for i in range(5000)) + b'\xf7'
        t0 = time.time()
        self.midi_out(dump)
        self.pump(6, lambda: len(self.midi) >= len(dump))
        self.assertEqual(bytes(self.midi), dump)
        self.assertGreater(time.time() - t0, 0.15)
        self.assertLess(time.time() - t0, 1.0)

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


class Memory:
    """Just enough of Unicorn for the functions that patch memory."""

    def __init__(self, base, size):
        self.base, self.data = base, bytearray(size)

    def mem_read(self, at, n):
        return self.data[at - self.base:at - self.base + n]

    def mem_write(self, at, data):
        self.data[at - self.base:at - self.base + len(data)] = data


class Mending(unittest.TestCase):
    NONE = 0xFFFFFFFF

    def heap(self, orders=20):
        """A heap of 16 bytes << orders with two free blocks."""
        base = bridge.HEAP + 0x100
        heads = base + (16 << orders)
        m = Memory(bridge.HEAP, 0x100 + (16 << orders) + 0x100)
        m.mem_write(bridge.HEAP, struct.pack('>5I', 1, base, 0, heads, orders))
        lists = [self.NONE] * (orders + 1)
        lists[4], lists[15] = 0x40, 0x28000
        m.mem_write(heads, struct.pack('>%dI' % len(lists), *lists))
        for order, block in ((4, 0x40), (15, 0x28000)):
            m.mem_write(base + 16 * block, struct.pack('>3I', 1, self.NONE, self.NONE))
            m.mem_write(base + 16 * (block + (1 << order)) - 4,
                        struct.pack('>I', 1 << order))
        return m, base + 16 * 0x28000

    def test_a_sound_heap_is_left_alone(self):
        m, _ = self.heap()
        before = bytes(m.data)
        self.assertEqual(bridge.mend_heap(m), 0)
        self.assertEqual(bytes(m.data), before)

    def test_what_the_first_start_wipes_comes_back(self):
        m, block = self.heap()
        before = bytes(m.data)
        m.mem_write(block, bytes(0x80000))
        self.assertEqual(bridge.mend_heap(m), 1)
        self.assertEqual(bytes(m.data), before)

    def test_another_version_is_not_touched(self):
        m, block = self.heap()
        m.mem_write(block, bytes(0x80000))
        m.mem_write(bridge.HEAP, b'\x12\x34')
        before = bytes(m.data)
        self.assertEqual(bridge.mend_heap(m), 0)
        self.assertEqual(bytes(m.data), before)

    def test_the_third_give_is_found_by_its_caller(self):
        m = Memory(0x40001000, 0x1000)
        m.mem_write(0x40001840, bytes.fromhex(
            '2f0240c246fc27002f2f00084ebafc8446c2'))
        self.assertEqual(bridge.queue_give(m, 0x400017e0), 0x400014d2)
        self.assertIsNone(bridge.queue_give(m, 0x40001900))


if __name__ == '__main__':
    unittest.main()
