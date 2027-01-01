# SPDX-License-Identifier: GPL-2.0-or-later
"""The MIDI port model, run by real ColdFire code on digiemu's own CPU.

The program below (written for this test, nothing of Elektron's) uses the port
the way the Digitakt's OS does: DMA channel 36 fills a ring, its interrupt
copies what is new to a second ring and has channel 37 send that.

    PYTHONPATH=<digiemu checkout> python -m unittest test_midi_port.py
"""
import struct
import unittest

from emu import edma_sw as e
from emu.harness import Machine
from emu.longrun import spin
from emu.pit import Pits
from unicorn.m68k_const import UC_M68K_REG_A7, UC_M68K_REG_SR

import midi_port

CODE = 0x40100000
PROGRAM = bytes.fromhex(
    # main: allow interrupts, wait for ever
    '46fc2000' '60fe'
)
# In memory at VARS: the place in the rings, the place up to which it has been
# sent, whether channel 37 is busy, and a byte for the UART's own interrupt.
VARS, IN_RING, OUT_RING = 0x40200000, 0x40208000, 0x40210000
PLACE, SENT, BUSY, BYTE = VARS, VARS + 4, VARS + 8, VARS + 12
IPS = 10_000_000


def code(send):
    """`send`: where the routine is that starts channel 37 if there is
    something new and it is not busy. -> (that routine, both interrupts)"""
    c = bytearray()
    op = lambda h: c.extend(bytes.fromhex(h.replace(' ', '')))     # noqa: E731

    def branches_here(*places):
        for at in places:
            struct.pack_into('>h', c, at, len(c) - at)

    # send:
    op('4ab9 %08x 6600 0000' % BUSY); a = len(c) - 2
    op('2039 %08x' % PLACE)                     # d0 = place - sent
    op('90b9 %08x' % SENT)
    op('0280 00007fff 6700 0000'); b = len(c) - 2
    op('2239 %08x 0681 %08x' % (SENT, OUT_RING))
    op('23c1 fc0454a0')                         # source
    op('33c0 fc0454b4 33c0 fc0454bc')           # how many
    op('23f9 %08x %08x' % (PLACE, SENT))
    op('23c0 %08x' % BUSY)
    op('7225 13c1 fc044018')                    # channel 37: go
    branches_here(a, b)
    op('4e75')
    routine = bytes(c)

    # channel 36: copy what is new
    del c[:]
    op('46fc 2700 4fef fff0 48d7 0303')         # save d0-d1/a0-a1
    op('7024 13c0 fc04401c')                    # its interrupt: seen
    op('2039 %08x' % PLACE)
    loop = len(c)
    op('207c %08x d1c0' % IN_RING)              # a0 = in + d0
    op('b1f9 fc045490 6700 0000'); a = len(c) - 2   # as far as it got?
    op('227c %08x d3c0' % OUT_RING)             # a1 = out + d0
    op('1210 1281 5280 0280 00007fff')          # copy the byte, next
    op('60%02x' % ((loop - len(c) - 2) & 0xFF))
    branches_here(a)
    op('23c0 %08x 4eb9 %08x' % (PLACE, send))
    op('4cd7 0303 4fef 0010 4e73')
    received = bytes(c)

    # channel 37: done
    del c[:]
    op('46fc 2700 4fef fff0 48d7 0303')
    op('7025 13c0 fc04401c 42b9 %08x 4eb9 %08x' % (BUSY, send))
    op('4cd7 0303 4fef 0010 4e73')
    return routine, received, bytes(c)


# The UART's own interrupt: send the byte at VARS + 8 once, then mask itself.
UART = bytes.fromhex('2f00' '1039%08x' '670e' '13c0ec07400c' '4239%08x'
                     '6008' '7035' '13c0fc04c01c' '201f4e73'
                     % (BYTE, BYTE))


class MidiPort(unittest.TestCase):
    def machine(self, fast, level=4, speed=1.0):
        m = Machine()
        for page in (0x40000000, CODE, VARS, IN_RING, OUT_RING, 0x40300000,
                     midi_port.BASE, 0xFC040000, 0xFC050000, 0xFC080000):
            m.ensure(page)
        w = m.uc.mem_write
        w(CODE, PROGRAM)
        send, received, sent = code(CODE + 0x80)
        w(CODE + 0x80, send)
        for vector, at, handler in ((156, 0x100, received),
                                    (157, 0x200, sent), (181, 0x280, UART)):
            w(CODE + at, handler)
            w(0x40000000 + vector * 4, struct.pack('>I', CODE + at))
            w(0xFC04C040 + vector - 128, bytes([level]))            # ICR
        # As a snapshot has it: programmed before the model was there.
        w(e.TCD_BASE + 36 * 32, struct.pack(
            e.TCD_FMT, 0xEC07400C, 15 << 3, 0, 1, 0, IN_RING, 1, 1, 0, 1, 2))
        w(e.TCD_BASE + 37 * 32, struct.pack(
            e.TCD_FMT, OUT_RING, 15 << 11, 1, 1, 0, 0xEC07400C, 1, 0, 0, 1, 10))
        w(midi_port.BASE + midi_port.UISR, b'\x03')
        m.install_exceptions()
        m.install_srtrap()
        m.uc.reg_write(UC_M68K_REG_SR, 0x2700)
        m.uc.reg_write(UC_M68K_REG_A7, 0x40380000)
        self.out = bytearray()
        self.port = midi_port.MidiPort(m, lambda: IPS, self.out.extend, speed)
        m.async_sources = (self.port,)
        self.m, self.fast, self.pc = m, fast, CODE
        self.pits = Pits(m, instr_per_sec=IPS)
        return self.port

    def run_for(self, seconds):
        self.pc, _, stop = spin(self.m, self.pc, int(seconds * IPS),
                                pits=self.pits, fast=self.fast)
        self.assertEqual(stop, 'limit')

    def test_every_byte_goes_in_and_out_once_and_in_order(self):
        for fast in (False, True):
            with self.subTest(fast=fast):
                port = self.machine(fast)
                data = bytes((i * 37) & 0xFF for i in range(400))
                port.feed(data)
                self.run_for(0.35)
                self.assertEqual(bytes(self.out), data)
                self.assertEqual(port.received, len(data))

    def test_it_is_as_fast_as_it_should_be(self):
        for speed, expected in ((1, 625), (8, 5000)):
            with self.subTest(speed=speed):
                port = self.machine(True, speed=speed)
                port.feed(bytes(8000))
                self.run_for(0.2)               # 625 bytes at 31250 baud
                self.assertAlmostEqual(port.received, expected, delta=70)

    def test_a_byte_waits_for_its_time(self):
        port = self.machine(True)
        port.feed(b'\x10', at=int(0.05 * IPS))
        port.feed(b'\x20', at=int(0.09 * IPS))
        self.run_for(0.04)
        self.assertEqual(bytes(self.out), b'')
        self.run_for(0.02)
        self.assertEqual(bytes(self.out), b'\x10')
        self.run_for(0.04)
        self.assertEqual(bytes(self.out), b'\x10\x20')

    def test_it_is_quiet_when_there_is_nothing_to_do(self):
        """The interrupt for "ready to send" is always allowed and always
        true. The handler masks it; forgetting that cost most of the speed."""
        port = self.machine(True)
        self.run_for(0.2)
        self.assertLessEqual(port.interrupts, 1)
        self.m.uc.mem_write(BYTE, b'\x42')
        port._masking(self.m.uc, 0, midi_port.INTC1 + midi_port.CIMR, 1, 53, None)
        self.run_for(0.2)
        self.assertEqual(bytes(self.out), b'\x42')
        self.assertLessEqual(port.interrupts, 3)

    def test_nothing_happens_without_the_interrupt(self):
        port = self.machine(True, level=0)
        port.feed(b'\x01\x02')
        self.run_for(0.02)
        self.assertEqual((port.interrupts, bytes(self.out)), (0, b''))

    def test_the_mask_survives_a_snapshot(self):
        port = self.machine(True)
        self.run_for(0.01)
        port.leave_registers()
        self.assertEqual(self.m.uc.mem_read(midi_port.BASE + midi_port.UISR, 1)[0], 3)


if __name__ == '__main__':
    unittest.main()
