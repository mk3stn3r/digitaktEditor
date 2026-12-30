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
        while block and self._until - time.monotonic() > 0.2:
            if abort is not None and abort():
                return
            time.sleep(0.02)

    def queued(self):
        left = self._until - time.monotonic()
        return max(0, int(left * self.rate / self.block + 0.999))

    def drain(self, abort=None):
        while self.queued() and not (abort is not None and abort()):
            time.sleep(0.02)

    def close(self):
        pass


def attach(link, headless):
    """Add the MIDI port, the audio path and quitting to digiemu's classes."""
    from emu import audioout, gui
    import midi_port

    EditorOut.link = link
    audioout.WaveOut = EditorOut
    speed = float(os.environ.get('DIGITAKT_MIDI_SPEED') or 1)

    drain, save = gui.Emulator._drain_input, gui.Emulator._save_session

    def drain_input(self, m, profile, pc):
        port = getattr(self, '_midi_port', None)
        if port is None:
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
            link.status('running', '%s %s' % (
                getattr(self.device, 'name', 'Digitakt'),
                getattr(self.firmware, 'version', '')))
        self._midi_anchor = (self._pits.now, self._paced)
        return drain(self, m, profile, pc)

    def save_session(self, *args):
        port = getattr(self, '_midi_port', None)
        if port is not None:
            port.leave_registers()
        return save(self, *args)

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
