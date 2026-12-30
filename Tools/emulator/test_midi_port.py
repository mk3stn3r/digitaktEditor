# SPDX-License-Identifier: GPL-2.0-or-later
"""The MIDI port model, run by real ColdFire code on digiemu's own CPU.

The program below (written for this test, nothing of Elektron's) enables the
receive interrupt, and its handler and main loop use the port the way the
manual describes: every byte that comes in goes back out, plus one.

    PYTHONPATH=<digiemu checkout> python -m unittest test_midi_port.py
"""
import struct
import unittest

from emu.harness import Machine
from emu.longrun import spin
from emu.pit import Pits
from unicorn.m68k_const import UC_M68K_REG_A7, UC_M68K_REG_SR

import midi_port

CODE = 0x40100000
PROGRAM = bytes.fromhex(
    "46fc2000203940200000b0b94020000467f2207940200004d1fc402010001210"
    "52811439ec0740040802000267f413c1ec07400c52b94020000460c800000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "4feffff448d701031039ec0740140800000167281039ec07400408000000671c"
    "207940200000d1fc402010001239ec07400c108152b94020000060d84cd70103"
    "4fef000c4e73")
ISR = CODE + 0x80
IPS = 10_000_000


class MidiPort(unittest.TestCase):
    def machine(self, fast, level=4, mask=midi_port.INT_RX):
        m = Machine()
        for page in (0x40000000, CODE, 0x40200000, 0x40300000,
                     midi_port.BASE, 0xFC04C000, 0xFC050000, 0xFC080000):
            m.ensure(page)
        m.uc.mem_write(CODE, PROGRAM)
        m.uc.mem_write(0x40000000 + midi_port.VECTOR * 4, struct.pack('>I', ISR))
        m.uc.mem_write(0xFC04C040 + 53, bytes([level]))        # ICR
        # As a snapshot has it: programmed before the model was there.
        m.uc.mem_write(midi_port.BASE + midi_port.UISR, bytes([mask]))
        m.install_exceptions()
        m.install_srtrap()
        m.uc.reg_write(UC_M68K_REG_SR, 0x2700)
        m.uc.reg_write(UC_M68K_REG_A7, 0x40380000)
        self.out = bytearray()
        self.port = midi_port.MidiPort(m, lambda: IPS, self.out.extend)
        m.async_sources = (self.port,)
        self.m, self.fast, self.pc = m, fast, CODE
        self.pits = Pits(m, instr_per_sec=IPS)
        return self.port

    def run_for(self, seconds):
        self.pc, _, stop = spin(self.m, self.pc, int(seconds * IPS),
                                pits=self.pits, fast=self.fast)
        self.assertEqual(stop, 'limit')

    def test_every_byte_arrives_once_and_in_order(self):
        for fast in (False, True):
            with self.subTest(fast=fast):
                port = self.machine(fast)
                data = bytes((i * 37) & 0xFF for i in range(400))
                port.feed(data)
                self.run_for(0.25)
                self.assertEqual(bytes(self.out),
                                 bytes((b + 1) & 0xFF for b in data))
                self.assertEqual(port.received, len(data))

    def test_it_is_as_fast_as_a_cable(self):
        port = self.machine(True)
        port.feed(bytes(2000))
        self.run_for(0.2)                       # 625 bytes at 31250 baud
        self.assertAlmostEqual(len(self.out), 625, delta=20)

    def test_a_byte_waits_for_its_time(self):
        port = self.machine(True)
        port.feed(b'\x10', at=int(0.05 * IPS))
        self.run_for(0.04)
        self.assertEqual(bytes(self.out), b'')
        self.run_for(0.02)
        self.assertEqual(bytes(self.out), b'\x11')

    def test_nothing_happens_without_the_interrupt(self):
        for level, mask in ((0, midi_port.INT_RX), (4, 0)):
            with self.subTest(level=level, mask=mask):
                port = self.machine(True, level, mask)
                port.feed(b'\x01\x02')
                self.run_for(0.02)
                self.assertEqual((port.interrupts, bytes(self.out)), (0, b''))

    def test_the_mask_survives_a_snapshot(self):
        port = self.machine(True)
        port.feed(b'\x01')
        self.run_for(0.01)                      # the handler has read UISR
        port.leave_registers()
        self.assertEqual(self.m.uc.mem_read(midi_port.BASE + midi_port.UISR, 1)[0],
                         midi_port.INT_RX)


if __name__ == '__main__':
    unittest.main()
