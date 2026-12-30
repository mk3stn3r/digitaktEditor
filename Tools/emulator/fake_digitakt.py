# SPDX-License-Identifier: GPL-2.0-or-later
"""An instrument for the tests, for machines without Elektron's firmware.

digiemu's processor, timers and panel and the bridge's MIDI port are the real
ones. The program is the few instructions of test_midi_port.py, which send back
every byte plus one; System Exclusive comes back unchanged instead, so that it
stays valid. A note sounds as a plain tone.
"""
import math
import struct
import time


def install(portable):
    from emu import dtpanel, gui

    class Folder:
        root = '/fake'

    portable.list_firmware_dirs = lambda home=None: [home]
    portable.status_of = lambda d, **kw: {
        'fwdir': d, 'label': 'Digitakt OS test', 'device': 'dt1',
        'status': portable.READY}

    def worker_panel(fwdir, err=None):
        panel = portable.PANELS['dt1']
        module = (portable._panel_module(panel) if panel != 'dtk_headless'
                  else __import__('sys').modules[panel])
        return module.main(['/fake/gui.snap', '--syx', '/fake/x.syx', '--app'])
    portable.worker_panel = worker_panel
    gui.Emulator._run = run
    # The window's own check of the thread and its messages stay as they are.
    assert dtpanel.DigitaktPanel


def run(self):
    from emu import device
    from emu.pit import Pits
    from emu.longrun import spin
    import test_midi_port as t

    class Timers(Pits):
        sources = property(lambda s: [s])

    case = t.MidiPort()
    case.machine(True)                      # memory, program, handler
    m, pc = case.m, t.CODE
    m.async_sources = ()                    # the bridge brings its own port
    for h in case.port._hooks:
        m.uc.hook_del(h)
    # The program adds one; let it be a plain echo.
    m.uc.mem_write(t.CODE + t.PROGRAM.index(b'\x52\x81'), b'\x4e\x71')

    self.device = next(d for d in device.load_all() if d.short == 'dt1')
    self.button_names = {0: '1'}
    self.audio_cfg = {'rate': 48000}
    self._pits = pits = Timers(m, instr_per_sec=t.IPS)
    self.ready.set()
    self._pace_t0 = time.time()
    phase, sent, seen = 0.0, 0.0, 0
    while not self.stop_flag.is_set():
        pc = self._drain_input(m, None, pc)
        port = self._midi_port
        pc, executed, stop = spin(m, pc, t.IPS // 200, pits=pits, fast=True)
        assert stop == 'limit', stop
        self._paced += executed / t.IPS
        ahead = self._paced - (time.time() - self._pace_t0)
        if ahead > 0.003:
            time.sleep(min(ahead, 0.05))
        # A light for every byte, and a tone while bytes arrive.
        loud = 0.2 if port.received != seen else 0.0
        self.fb[port.received % len(self.fb)] = 1
        seen = port.received
        n = int((self._paced - sent) * 48000)
        sent += n / 48000
        pcm = bytearray()
        for _ in range(n):
            phase += 2 * math.pi * 440 / 48000
            v = int(32767 * loud * math.sin(phase))
            pcm += struct.pack('<hh', v, v)
        self._live_write(bytes(pcm))
