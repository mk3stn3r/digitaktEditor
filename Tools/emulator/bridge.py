#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Runs digiemu's Digitakt for the pattern editor.

The editor starts this program, which opens digiemu's own panel (or none, with
--headless) and connects the instrument's MIDI sockets and its audio output to
the editor over a local connection. digiemu itself is not changed: what it
lacks is added from here.

    bridge.py --digiemu DIR --home DIR --connect PORT --token TEXT [--headless]
    bridge.py --digiemu DIR --home DIR --setup FIRMWARE.syx [--yes]
    bridge.py --digiemu DIR --home DIR --status

The connection carries frames both ways: one letter, the length as four bytes
(little-endian), and the content.

    to the editor    H token
                     S status, as JSON: state, text
                     M MIDI bytes
                     A audio: 48 kHz, 16 bit, stereo
    from the editor  M four bytes: microseconds from now; then MIDI bytes
                     Q quit; so does closing the connection
"""
import argparse
import json
import os
import queue
import socket
import struct
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FRAME = struct.Struct('<cI')
MAX_FRAME = 1 << 20

# Notes are given this long to get here and into the running step, so that they
# keep their distances instead of arriving in lumps.
MIDI_DELAY = 0.012


class Link:
    """The connection to the editor. Sending never waits: the emulator's
    thread must not stand still because the editor is busy."""

    def __init__(self, port, token):
        self.sock = socket.create_connection(('127.0.0.1', port), 10)
        self.sock.settimeout(None)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.quit = threading.Event()
        self.on_midi = None             # (host time it is due, bytes)
        self._out = queue.Queue(maxsize=2000)
        self.send(b'H', token.encode())
        threading.Thread(target=self._sender, daemon=True).start()
        threading.Thread(target=self._reader, daemon=True).start()

    def send(self, kind, data):
        try:
            self._out.put_nowait(FRAME.pack(kind, len(data)) + data)
        except queue.Full:
            pass

    def status(self, state, text=''):
        print('[bridge] %s %s' % (state, text), flush=True)
        self.send(b'S', json.dumps({'state': state, 'text': text}).encode())

    def close(self):
        """Let what is queued out first: the last status matters."""
        self._out.put(None)
        deadline = time.monotonic() + 2
        while not self._out.empty() and time.monotonic() < deadline:
            time.sleep(0.01)
        time.sleep(0.05)
        self.sock.close()

    def _sender(self):
        try:
            while (frame := self._out.get()) is not None:
                self.sock.sendall(frame)
        except OSError:
            self.quit.set()

    def _exactly(self, n):
        data = b''
        while len(data) < n:
            part = self.sock.recv(n - len(data))
            if not part:
                raise OSError('the editor closed the connection')
            data += part
        return data

    def _reader(self):
        try:
            while True:
                kind, length = FRAME.unpack(self._exactly(FRAME.size))
                if length > MAX_FRAME:
                    raise OSError('not a frame')
                data = self._exactly(length)
                if kind == b'Q':
                    break
                if kind == b'M' and length > 4 and self.on_midi:
                    delay, = struct.unpack('<I', data[:4])
                    self.on_midi(time.time() + delay / 1e6, data[4:])
        except OSError as exc:
            print('[bridge] %s' % exc, flush=True)
        self.quit.set()


class EditorOut:
    """Stands in for digiemu's sound card: the editor plays the audio."""

    link = None

    def __init__(self, rate=48000, channels=2, buffers=16, block_ms=20):
        if rate != 48000 or channels != 2:
            raise OSError('only 48 kHz stereo goes to the editor')
        self.rate, self.gain = rate, 1.0
        self.block = rate * block_ms // 1000
        self.dropped = 0
        self._until = 0.0           # when the editor has played all of it

    def write(self, pcm, block=False, abort=None):
        from emu import audioout
        if self.gain != 1.0:
            pcm = audioout.apply_gain(pcm, self.gain)
        self.link.send(b'A', bytes(pcm))
        now = time.monotonic()
        self._until = max(self._until, now) + len(pcm) / 4 / self.rate
        if not block:                   # the editor keeps no more than this
            self._until = min(self._until, now + 0.25)
        while block and self._until - time.monotonic() > 0.2:
            if abort is not None and abort():
                return
            time.sleep(0.02)

    def queued(self):
        """Never none: digiemu would hold back 80 ms to fill up its buffer
        again, and the editor, which has a buffer of its own, would run dry
        because of that."""
        return max(1, self._left())

    def _left(self):
        left = self._until - time.monotonic()
        return max(0, int(left * self.rate / self.block + 0.999))

    def drain(self, abort=None):
        while self._left() and not (abort is not None and abort()):
            time.sleep(0.02)

    def close(self):
        pass


# OS 1.53's memory manager: its control block, and what it holds there.
HEAP = 0x4020BB14


def mend_heap(uc):
    """Repair what OS 1.53's own first start damages. -> blocks mended.

    With an empty +Drive it unpacks 512 KB of factory data into a buffer of
    256 KB (0x400e5710), over the header of the free block behind it. On a
    device that is gone with the next power-on. Here the first start is what
    every session goes on from, and the next one to ask for that block - a
    SysEx dump does - brought the whole user interface down.

    A free block is in a list by size and starts with NOT (previous + next),
    previous, next, all -1 when alone; its last word is its size. All of it
    zero cannot be, so such a block is made one that is alone in its list.
    """
    word = lambda a: struct.unpack('>I', uc.mem_read(a, 4))[0]     # noqa: E731
    NONE, mended = 0xFFFFFFFF, 0
    try:
        ready, base, _, heads, orders = struct.unpack('>5I', uc.mem_read(HEAP, 20))
        if ready != 1 or orders != 20 or heads != base + (16 << orders):
            return 0                    # another version keeps it elsewhere
        for order in range(orders + 1):
            block = word(heads + 4 * order)
            if block == NONE or block >= 1 << orders:
                continue
            at = base + 16 * block
            if uc.mem_read(at, 12) != bytes(12):
                continue
            uc.mem_write(at, struct.pack('>3I', 1, NONE, NONE))
            uc.mem_write(at + (16 << order) - 4, struct.pack('>I', 1 << order))
            mended += 1
    except Exception as exc:                            # noqa: BLE001
        print('[bridge] the heap was not looked at: %s' % exc, flush=True)
    return mended


def queue_give(uc, near):
    """-> the function that gives a semaphore for the OS's message queues, or
    None. digiemu does not know it. Behind give_b there is a small function
    that does nothing but call it with interrupts off: move.l d2,-(sp);
    move sr,d2; move #$2700,sr; move.l 8(sp),-(sp); jsr d16(pc)."""
    if near is None:
        return None
    code = bytes(uc.mem_read(near, 0x200))
    at = code.find(bytes.fromhex('2f0240c246fc27002f2f00084eba'))
    if at < 0:
        return None
    pc = at + 14
    return near + pc + struct.unpack('>h', code[pc:pc + 2])[0]


def waits_are_real(build):
    """digiemu ends waits for hardware it does not have by pretending that it
    answered ("unblock" in emu/longrun.py), and lists those it must leave
    alone. The OS's task for incoming MIDI is not on that list: nothing ever
    woke it. Once a message does, its next wait would end at once, for ever,
    and nothing of lower priority would run again. So: a semaphore that has
    been given for real has somebody who gives it, and is left alone from then
    on. -> `build` with that added."""
    def built(*args, **kwargs):
        result = build(*args, **kwargs)
        m, ev, at = result[0], result[1], result[5]
        skip = ev.get('unblock_skip')
        if skip is not None:
            from unicorn.m68k_const import UC_M68K_REG_A7
            from emu import config, symbols
            with open(config.main_image(), 'rb') as image:
                profile = symbols.resolve(image.read())
            gives = {profile.give, profile.give_b} - {None}
            third = queue_give(m.uc, profile.give_b)
            if third:
                gives.add(third)
            else:
                print('[bridge] incoming MIDI may stall this version',
                      flush=True)

            def given(uc, address, size, data):
                sp = uc.reg_read(UC_M68K_REG_A7)
                skip.add(struct.unpack('>I', uc.mem_read(sp + 4, 4))[0])
            for give in gives:
                at(give, given)
        return result
    return built


class Speed:
    """Says so when this computer cannot keep up, which is heard as gaps."""

    SECONDS, ENOUGH = 5.0, 0.97

    def __init__(self, link, name):
        self.link, self.name = link, name
        self.since = None
        self.slow = 0

    def look(self, emulated):
        now = time.monotonic()
        if self.since is None:
            self.since = now, emulated
            return
        seconds = now - self.since[0]
        if seconds < self.SECONDS:
            return
        speed = (emulated - self.since[1]) / seconds
        self.since = now, emulated
        was = self.slow >= 2
        self.slow = self.slow + 1 if speed < self.ENOUGH else 0
        if self.slow == 2:
            self.link.status('running', '%s, but at %d %% of its speed. This '
                             'computer is too busy, so the sound has gaps.'
                             % (self.name, 100 * speed))
        elif was and not self.slow:
            self.link.status('running', self.name)


def attach(link, headless):
    """Add the MIDI port, the audio path and quitting to digiemu's classes."""
    from emu import audioout, gui, snapshot
    import midi_port

    # A saved session counts its instructions, and is refused when that does
    # not fit 32 bits: after 67 seconds of playing. It is an ordinary number.
    def is_int(value, low=0, high=(1 << 63) - 1):
        return type(value) is int and low <= value <= high
    snapshot._is_int = is_int

    EditorOut.link = link
    audioout.WaveOut = EditorOut
    speed = float(os.environ.get('DIGITAKT_MIDI_SPEED') or 8)

    drain, save = gui.Emulator._drain_input, gui.Emulator._save_session

    def drain_input(self, m, profile, pc):
        port = getattr(self, '_midi_port', None)
        if port is None:
            mended = mend_heap(m.uc)
            if mended:
                print('[bridge] mended %d free blocks' % mended, flush=True)
            ips = lambda: self._pits.sources[0].ips                # noqa: E731
            port = self._midi_port = midi_port.MidiPort(
                m, ips, lambda data: link.send(b'M', data), speed=speed)
            port.now = self._pits.now
            m.async_sources = tuple(getattr(m, 'async_sources', ())) + (port,)

            def arrived(due, data):
                # Host time to emulated time, from where the last chunk began.
                now, paced = self._midi_anchor
                ahead = due + MIDI_DELAY - self._pace_t0 - paced
                port.feed(data, now + int(ahead * ips()) if ahead > 0 else 0)
            self._midi_anchor = (self._pits.now, self._paced)
            link.on_midi = arrived
            name = '%s %s' % (getattr(self.device, 'name', 'Digitakt'),
                              getattr(self.firmware, 'version', ''))
            self._speed = Speed(link, name)
            link.status('running', name)
        # Time that was lost is lost. Catching up with all of it would only
        # keep the computer busy and send the editor sound it has to skip.
        behind = time.time() - self._pace_t0 - self._paced
        if behind > 0.25:
            self._pace_t0 += behind - 0.05
        self._midi_anchor = (self._pits.now, self._paced)
        self._speed.look(self._paced)
        return drain(self, m, profile, pc)

    def save_session(self, *args):
        port = getattr(self, '_midi_port', None)
        if port is not None:
            port.leave_registers()
        return save(self, *args)

    gui.build = waits_are_real(gui.build)
    gui.Emulator._drain_input = drain_input
    gui.Emulator._save_session = save_session

    if headless:
        return
    from emu import dtpanel
    tick = dtpanel.DigitaktPanel._tick

    def panel_tick(self):
        if link.quit.is_set():
            self.after_idle(self.quit_all)
            return
        tick(self)
    dtpanel.DigitaktPanel._tick = panel_tick


class Headless:
    """A panel module without a window, for portable._run_panel."""

    def __init__(self, link):
        self.link = link

    def main(self, argv):
        from emu import dtpanel, gui
        args = dtpanel.parse_args(argv)
        emu = gui.Emulator(args.snapshot, syx=args.syx, audio=args.audio,
                           save_on_exit=args.save_on_exit)
        emu.start()
        while emu.is_alive() and not self.link.quit.wait(0.1):
            pass
        emu.stop_flag.set()
        emu.join()

        class Ended:
            samples_added = None
        ended = Ended()
        ended.emu = emu
        if emu.error:
            print('[bridge] %s' % emu.error, flush=True)
        return dtpanel.DigitaktPanel.exit_code(ended)

    INCOMPATIBLE = 4


class Lines:
    """A text stream that turns progress lines into status messages."""

    def __init__(self, link, state):
        self.link, self.state, self.rest = link, state, ''

    def write(self, text):
        *lines, self.rest = (self.rest + text).replace('\r', '\n').split('\n')
        for line in lines:
            if line.strip():
                self.link.status(self.state, line.strip())

    def flush(self):
        pass

    def isatty(self):
        return False


def digitakts(portable, home):
    """The set-up Digitakt firmwares, the one used last first."""
    found = [portable.status_of(d) for d in portable.list_firmware_dirs(home)]
    found = [i for i in found if i['device'] == 'dt1'
             or i['status'] in (portable.RUNNING, portable.BUILDING)]
    return sorted(found, reverse=True, key=lambda i: max(
        [os.path.getmtime(os.path.join(i['fwdir'], n))
         for n in os.listdir(i['fwdir'])] or [0]))


def session(portable, link, home, headless):
    """Play until the panel closes. Loading samples and a new version of the
    emulator both need the firmware started again, which is done here."""
    found = digitakts(portable, home)
    if not found:
        link.status('failed', 'No Digitakt firmware is set up.')
        return 1
    fwdir, label = found[0]['fwdir'], found[0]['label']
    if headless:
        sys.modules['dtk_headless'] = Headless(link)
        portable.PANELS['dt1'] = 'dtk_headless'

    again = (portable.EXIT_NOT_READY, portable.EXIT_INCOMPATIBLE,
             portable.EXIT_SAMPLES_ADDED)
    rc, rebuilt = portable.EXIT_OK, False
    while not link.quit.is_set():
        link.status('starting', label)
        # Switched off and on again quickly, the last one may still be saving.
        for _ in range(40):
            if link.quit.is_set() or not portable.lock_holder(fwdir):
                break
            link.quit.wait(0.5)
        rc = portable.worker_panel(fwdir)
        link.on_midi = None
        # Once is enough, except after samples: that is the user's doing.
        if rc not in again or (rebuilt and rc != portable.EXIT_SAMPLES_ADDED):
            break
        rebuilt = True
        paths = portable.open_paths(fwdir)
        rc = portable.build_in_worker(paths, label, Lines(link, 'building'),
                                      rebuild=True)
        if rc != portable.EXIT_OK:
            break
    if rc == portable.EXIT_BUSY:
        link.status('failed', 'It is already running in another window.')
    elif rc == portable.EXIT_USAGE:         # here: the session was not saved
        link.status('failed', 'The session could not be saved. See the log.')
    elif rc != portable.EXIT_OK:
        link.status('failed', 'It stopped with an error. See the log.')
    else:
        link.status('stopped')
    return rc


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--digiemu', required=True)
    p.add_argument('--home', required=True)
    p.add_argument('--connect', type=int)
    p.add_argument('--token', default='')
    p.add_argument('--headless', action='store_true')
    p.add_argument('--setup')
    p.add_argument('--yes', action='store_true')
    p.add_argument('--status', action='store_true')
    a = p.parse_args()
    # The editor's open files came along: a sound card among them would stay
    # taken for as long as this runs.
    os.closerange(3, 1024)

    home = os.path.abspath(a.home)
    setup = os.path.abspath(a.setup) if a.setup else None
    code = os.path.abspath(a.digiemu)
    os.makedirs(home, exist_ok=True)
    os.chdir(code)
    sys.path[:0] = [code, HERE]
    from emu import portable

    if a.status:
        for i in digitakts(portable, home):
            print('%s: %s' % (i['label'], i['status']))
        return 0
    if setup:
        rc = portable.add_firmware(setup, yes=a.yes, home=home)
        if rc == 0:                     # the editor looks for this
            open(os.path.join(home, 'ready'), 'w').close()
        return rc

    if not a.connect:
        p.error('--connect, --setup or --status is needed')
    sys.stdout = sys.stderr = open(os.path.join(home, 'bridge.log'), 'w',
                                   buffering=1, encoding='utf-8')
    link = Link(a.connect, a.token)
    if os.environ.get('DIGITAKT_FAKE'):         # for the tests: no firmware
        import fake_digitakt
        fake_digitakt.install(portable)
    try:
        attach(link, a.headless)
        rc = session(portable, link, home, a.headless)
    except BaseException as exc:                        # noqa: BLE001
        import traceback
        traceback.print_exc()
        link.status('failed', '%s: %s' % (type(exc).__name__, exc))
        rc = 1
    link.close()
    return rc


if __name__ == '__main__':
    sys.exit(main())
