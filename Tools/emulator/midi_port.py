# SPDX-License-Identifier: GPL-2.0-or-later
"""The Digitakt's MIDI IN and OUT, which digiemu does not model.

The sockets hang on UART9 of the MCF5441x (0xEC074000, vector 181), and the
firmware serves them with an ordinary interrupt handler: no DMA. Without a
model its registers are plain memory, so nothing ever arrives or leaves. This
adds the chip's side of it (reference manual, chapter "UART Modules"):

    +0x04  USR (read)      status: RXRDY, FFULL, TXRDY, TXEMP
    +0x08  UCR (write)     commands: reset, enable, disable
    +0x0C  URB / UTB       the next received byte / the byte to send
    +0x14  UISR / UIMR     which interrupts are asserted / allowed

Bytes arrive at the speed of a real cable, 31250 baud in emulated time, so the
firmware never sees more than on a real device. Sending takes no time.
"""
import collections
import struct
import threading

from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.m68k_const import UC_M68K_REG_SR

BASE = 0xEC074000
VECTOR = 181                    # INTC1, source 53
USR, UCR, BUFFER, UISR = 0x04, 0x08, 0x0C, 0x14

RXRDY, FFULL, TXRDY, TXEMP = 0x01, 0x02, 0x04, 0x08     # in USR
INT_TX, INT_RX = 0x01, 0x02                             # in UISR and UIMR
FFULL_SELECT = 0x40             # UMR1: interrupt on a full FIFO, not one byte

FIFO = 4                        # what the receiver holds
BYTE_SECONDS = 10 / 31250.0     # start bit, eight data bits, stop bit

# A request the CPU's interrupt mask refuses stays asserted; it is offered
# again this many instructions later (emu/pit.py uses the same for the timers).
RETRY = 2048


class MidiPort:
    """An event source for emu.longrun.spin, and the port's two directions.

    `sink(bytes)` gets what the firmware sends, on the emulator's thread.
    `feed` may be called from any thread.
    """

    def __init__(self, m, ips, sink, level=None, speed=1.0):
        from emu.pit import interrupt_level
        self.m = m
        self.ips = ips                      # callable: instructions a second
        self.sink = sink
        self.level = level or (lambda: interrupt_level(m, VECTOR))
        self.speed = speed
        self.now = 0
        self.fifo = collections.deque()
        self.waiting = collections.deque()  # (earliest instruction, byte)
        self.lock = threading.Lock()
        self.next_at = 0                    # when the cable is free again
        self.sent = bytearray()
        self.received = self.interrupts = 0
        # What the firmware programmed before this model existed is still in
        # the memory behind the registers.
        self.mask = self._peek(UISR)
        self.mode = self._peek(0)
        self._hooks = [
            m.uc.hook_add(UC_HOOK_MEM_READ, self._read,
                          begin=BASE, end=BASE + 0x1F),
            m.uc.hook_add(UC_HOOK_MEM_WRITE, self._write,
                          begin=BASE, end=BASE + 0x1F)]

    # -- from outside ------------------------------------------------------
    def feed(self, data, at=0):
        """Put bytes on the cable, not before instruction `at`."""
        with self.lock:
            self.waiting.extend((at, b) for b in data)

    def leave_registers(self):
        """Put the mask back into memory, for a snapshot that is about to be
        saved: the next session reads it from there."""
        self._poke(UISR, self.mask)
        self._poke(0, self.mode)

    # -- the event source --------------------------------------------------
    def step(self, done, limit):
        """How far the CPU may run before this wants a turn."""
        if self._asserted():
            return RETRY
        look = max(1, int(self.ips() / 200))    # something may arrive any time
        with self.lock:
            if not self.waiting:
                return look
            due = max(self.next_at, self.waiting[0][0])
        return max(1, min(int(due - done), look))

    def service(self, done):
        self.now = done
        self._arrivals()
        self._flush()
        if not self._asserted():
            return
        level = self.level()
        if not level:
            return
        if (self.m.uc.reg_read(UC_M68K_REG_SR) >> 8) & 7 >= level:
            return
        if self.m.raise_vector(VECTOR, level=level):
            self.interrupts += 1

    # -- the chip ----------------------------------------------------------
    def _arrivals(self):
        with self.lock:
            byte = max(1, int(self.ips() * BYTE_SECONDS / self.speed))
            while self.waiting and len(self.fifo) < FIFO:
                due = max(self.next_at, self.waiting[0][0])
                if due > self.now:
                    break
                self.fifo.append(self.waiting.popleft()[1])
                self.received += 1
                # Bytes keep their distance, but a late turn is made up for.
                self.next_at = max(due, self.now - FIFO * byte) + byte

    def _status(self):
        """UISR: what could interrupt, allowed or not. Nothing is slow to
        send here, so there is always room for a byte."""
        ready = len(self.fifo) >= (FIFO if self.mode & FFULL_SELECT else 1)
        return INT_TX | (INT_RX if ready else 0)

    def _asserted(self):
        return self._status() & self.mask

    def _read(self, uc, access, address, size, value, data):
        offset = address - BASE
        if offset == USR:
            v = TXRDY | TXEMP
            if self.fifo:
                v |= RXRDY
            if len(self.fifo) >= FIFO:
                v |= FFULL
            self._poke(USR, v)
        elif offset == BUFFER:
            self._poke(BUFFER, self.fifo.popleft() if self.fifo else 0)
        elif offset == UISR:
            self._poke(UISR, self._status())

    def _write(self, uc, access, address, size, value, data):
        offset = address - BASE
        value &= 0xFF
        if offset == BUFFER:
            self.sent.append(value)
        elif offset == UISR:
            self.mask = value
        elif offset == 0:
            self.mode = value
        elif offset == UCR and (value >> 4) & 7 == 2:   # reset the receiver
            self.fifo.clear()

    def _flush(self):
        if self.sent:
            out = bytes(self.sent)
            del self.sent[:]
            self.sink(out)

    def _peek(self, offset):
        self.m.ensure(BASE)
        return self.m.uc.mem_read(BASE + offset, 1)[0]

    def _poke(self, offset, value):
        self.m.uc.mem_write(BASE + offset, struct.pack('B', value))
