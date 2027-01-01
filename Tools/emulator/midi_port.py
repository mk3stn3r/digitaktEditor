# SPDX-License-Identifier: GPL-2.0-or-later
"""The Digitakt's MIDI IN and OUT, which digiemu does not model.

The sockets hang on UART9 of the MCF5441x (0xEC074000). What the firmware
(OS 1.53, 0x40002af8 and around) does with it:

    receiving   DMA channel 36 puts every byte into a ring of 32 KB and
                interrupts (vector 156); the handler reads up to where the
                channel has got to
    sending     single bytes through the UART's own interrupt (vector 181),
                which the handler masks in the interrupt controller when there
                is nothing left; longer pieces through DMA channel 37, which
                interrupts at the end (vector 157)

Without a model all of these registers are plain memory, so nothing ever
arrives or leaves. digiemu does not follow the interrupt controller's mask
commands either; they are kept here for these three sources, in the mask
register itself, so that a saved session has them, too.

Both directions run at `speed` times that of a real cable (31250 baud, in
emulated time). Taking in a pattern keeps the OS busy, and the faster it is over
the better: eight times was tried with OS 1.53.
"""
import collections
import struct
import threading

from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.m68k_const import UC_M68K_REG_SR

BASE = 0xEC074000
USR, UCR, BUFFER, UISR = 0x04, 0x08, 0x0C, 0x14
TXRDY, TXEMP = 0x04, 0x08               # in USR
INT_TX = 0x01                           # in UIMR

EDMA = 0xFC044000                       # its commands: channel number, one byte
SERQ, CERQ, CINT = 0x18, 0x19, 0x1C
RX, TX = 36, 37                         # channels
ALL = 0x40                              # in a command: every channel or source

INTC1 = 0xFC04C000
IMRH, SIMR, CIMR = 0x08, 0x1C, 0x1D
# Vector and source of INTC1 for the two channels and the UART itself.
VECTORS = {RX: 156, TX: 157, None: 181}
SOURCES = {v - 128 for v in VECTORS.values()}

BYTE_SECONDS = 10 / 31250.0     # start bit, eight data bits, stop bit

# A request the CPU's interrupt mask refuses stays asserted; it is offered
# again this many instructions later (emu/pit.py uses the same for the timers).
RETRY = 2048

# Bytes that follow each other are handed over in groups of up to this many:
# every interrupt also wakes the OS's MIDI task.
GROUP = 32


class MidiPort:
    """An event source for emu.longrun.spin, and the port's two directions.

    `sink(bytes)` gets what the firmware sends, on the emulator's thread.
    `feed` may be called from any thread.
    """

    def __init__(self, m, ips, sink, speed=1.0):
        self.m = m
        self.ips = ips                      # callable: instructions a second
        self.sink = sink
        self.speed = speed
        self.now = 0
        self.waiting = collections.deque()  # (earliest instruction, byte)
        self.lock = threading.Lock()
        self.next_at = 0                    # when the cable is free again
        self.group = 0                      # how many are to arrive together
        self.sent = bytearray()
        self.done = set()                   # channels asking for an interrupt
        self.send_block = False             # channel 37 has been switched on
        self.block = None                   # what it is sending: [bytes, sent]
        self.free_at = 0                    # when the last byte will be out
        self.received = self.interrupts = 0
        for base in (BASE, EDMA, INTC1):
            m.ensure(base)
        # What the firmware programmed before this model existed is still in
        # the memory behind the registers. A mask command from then is not,
        # which costs one interrupt: the handler finds nothing and masks it.
        self.mask = m.uc.mem_read(BASE + UISR, 1)[0]
        self._asserting = True
        hook = m.uc.hook_add
        self._hooks = [
            hook(UC_HOOK_MEM_READ, self._read, begin=BASE, end=BASE + 0x1F),
            hook(UC_HOOK_MEM_WRITE, self._write, begin=BASE, end=BASE + 0x1F),
            hook(UC_HOOK_MEM_WRITE, self._dma, begin=EDMA + SERQ,
                 end=EDMA + CINT),
            hook(UC_HOOK_MEM_WRITE, self._masking, begin=INTC1 + SIMR,
                 end=INTC1 + CIMR)]

    # -- from outside ------------------------------------------------------
    def feed(self, data, at=0):
        """Put bytes on the cable, not before instruction `at`."""
        with self.lock:
            self.waiting.extend((at, b) for b in data)

    def leave_registers(self):
        """Put the UART's mask back into memory, for a snapshot that is about
        to be saved: the next session reads it from there."""
        self.m.uc.mem_write(BASE + UISR, bytes([self.mask]))

    # -- the event source --------------------------------------------------
    def step(self, done, limit):
        """How far the CPU may run before this wants a turn."""
        if self.send_block:
            return 1
        due = done + max(1, int(self.ips() / 200))  # one may arrive any time
        if self._asserting:
            due = min(due, done + RETRY)
        if self.free_at > done:                 # a block's end, or a byte's
            due = min(due, self.free_at)
        with self.lock:
            if self.waiting:
                due = min(due, self._group_due())
        return max(1, int(due - done))

    def service(self, done):
        self.now = done
        if self.waiting:
            self._arrivals()
        if self.send_block:
            self._start_block()
        if self.block:
            self._go_on_with_block()
        if self.sent:
            out = bytes(self.sent)
            del self.sent[:]
            self.sink(out)
        if self.done or self._asserting:
            self._interrupt()

    def _interrupt(self):
        asked = sorted(self.done)
        self._asserting = False
        if self.mask & INT_TX:
            if self.free_at <= self.now:    # room for a byte
                asked.append(None)
            else:
                self._asserting = True      # not yet
        for who in asked:
            level = self._level(VECTORS[who])
            if not level:
                continue
            self._asserting = True
            if (self.m.uc.reg_read(UC_M68K_REG_SR) >> 8) & 7 >= level:
                continue
            if self.m.raise_vector(VECTORS[who], level=level):
                self.interrupts += 1
                return

    def _level(self, vector):
        from emu.pit import interrupt_level
        return interrupt_level(self.m, vector)

    # -- the DMA channels --------------------------------------------------
    def _group_due(self):
        """When the next group will be complete. With the lock held."""
        first = max(self.next_at, self.waiting[0][0])
        n = min(GROUP, len(self.waiting))
        due = first + (n - 1) * self._byte()
        if self.waiting[n - 1][0] > due:    # they belong to different moments
            n, due = 1, first
        self.group = n
        return due

    def _arrivals(self):
        from emu import edma_sw as e
        tcd = e.TCD_BASE + RX * 0x20
        came = bytearray()
        with self.lock:
            byte = self._byte()
            while self.waiting:
                due = self._group_due()
                if due > self.now:
                    break
                for _ in range(self.group):
                    came.append(self.waiting.popleft()[1])
                # Bytes keep their distance, but a late turn is made up for.
                self.next_at = max(due, self.now - 64 * byte) + byte
        if not came:
            return
        self.received += len(came)
        uc = self.m.uc
        modulo = (struct.unpack('>H', uc.mem_read(tcd + e.ATTR, 2))[0] >> 3) & 31
        to, = struct.unpack('>I', uc.mem_read(tcd + e.DADDR, 4))
        self.m.ensure(to)
        for b in came:
            uc.mem_write(to, bytes([b]))
            to = e.modulo_add(to, 1, modulo)
        uc.mem_write(tcd + e.DADDR, struct.pack('>I', to))
        self.done.add(RX)

    def _byte(self):
        return max(1, int(self.ips() * BYTE_SECONDS / self.speed))

    def _start_block(self):
        from emu import edma_sw as e
        self.send_block = False
        tcd = e.TCD_BASE + TX * 0x20
        uc = self.m.uc
        t = struct.unpack(e.TCD_FMT, uc.mem_read(tcd, 0x20))
        source, modulo = t[0], t[1] >> 11
        data = bytearray()
        for _ in range(e.iteration_count(t[6])):
            data += uc.mem_read(source, 1)
            source = e.modulo_add(source, 1, modulo)
        self.block = [bytes(data), 0]
        self.free_at = max(self.now, self.free_at) + len(data) * self._byte()
        self._progress(e, t[0], t[10] & ~e.CSR_DONE | e.CSR_ACTIVE)

    def _go_on_with_block(self):
        from emu import edma_sw as e
        data, sent = self.block
        left = -(-max(0, self.free_at - self.now) // self._byte())
        n = len(data) - min(left, len(data)) - sent
        if left and n < 8:                  # a few at a time will do
            return
        tcd = e.TCD_BASE + TX * 0x20
        t = struct.unpack(e.TCD_FMT, self.m.uc.mem_read(tcd, 0x20))
        source = e.modulo_add(t[0], n, t[1] >> 11)
        self.sent += data[sent:sent + n]
        self.block[1] += n
        if left:
            self._progress(e, source, t[10])
        else:
            self.block = None
            self._progress(e, source, t[10] & ~e.CSR_ACTIVE | e.CSR_DONE, t[9])
            self.done.add(TX)

    def _progress(self, e, source, csr, count=None):
        """What the channel writes back: where it is and how much is left."""
        tcd = e.TCD_BASE + TX * 0x20
        w = self.m.uc.mem_write
        if count is None:
            count = len(self.block[0]) - self.block[1]
        w(tcd + e.SADDR, struct.pack('>I', source))
        w(tcd + e.CITER, struct.pack('>H', count))
        w(tcd + e.CSR, struct.pack('>H', csr & 0xFFFF))

    # -- the registers -----------------------------------------------------
    def _read(self, uc, access, address, size, value, data):
        offset = address - BASE
        if offset == USR:
            out = self.free_at <= self.now
            uc.mem_write(address, bytes([TXRDY | TXEMP if out else 0]))
        elif offset == BUFFER:
            uc.mem_write(address, b'\0')
        elif offset == UISR:
            uc.mem_write(address, bytes([INT_TX]))

    def _write(self, uc, access, address, size, value, data):
        offset = address - BASE
        if offset == BUFFER:
            self.sent.append(value & 0xFF)
            self.free_at = max(self.now, self.free_at) + self._byte()
        elif offset == UISR:
            self.mask = value & 0xFF
            self._asserting = True          # to be looked at again

    def _dma(self, uc, access, address, size, value, data):
        command = address - EDMA
        for channel in (RX, TX):
            if not value & ALL and value & 0x3F != channel:
                continue
            if command == CINT:
                self.done.discard(channel)
            elif channel == TX and command in (SERQ, CERQ):
                self.send_block = command == SERQ

    def _masking(self, uc, access, address, size, value, data):
        before, = struct.unpack('>I', uc.mem_read(INTC1 + IMRH, 4))
        after = before
        low, = struct.unpack('>I', uc.mem_read(INTC1 + IMRH + 4, 4))
        was_low = low
        on = address == INTC1 + SIMR
        for source in SOURCES:
            if value & ALL or value & 0x3F == source:
                if source >= 32:
                    bit = 1 << source - 32
                    after = after | bit if on else after & ~bit
                else:
                    bit = 1 << source
                    low = low | bit if on else low & ~bit
        if (after, low) != (before, was_low):
            uc.mem_write(INTC1 + IMRH, struct.pack('>II', after, low))
            self._asserting = True
