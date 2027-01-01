# Digitakt Pattern Editor (JUCE)

A native desktop app for the Elektron Digitakt: edit patterns, upload samples
to the +Drive, and sequence a different sample on every step.

**It also works with no Digitakt attached.** Load audio into the local sample
pool and it plays your patterns through the computer's audio output, so you
can write offline and send the result to the machine later.

![the step grid](docs/images/pattern.png)

It comes in four versions that share the same engine and the same files:

| Version | Program | For |
|---|---|---|
| **Window** | `Digitakt Pattern Editor` | Everything, on a desktop |
| **Terminal** | `digitakt-tui` | A console or SSH, in the style of Midnight Commander. Needs no X |
| **Browser** | `digitakt-web` | Editing from a browser, also on a tablet. Needs no X |
| **VSTi** | `Digitakt Pattern Editor.vst3` | The editor as an instrument in a DAW |

`./build.sh all` builds them all; see [Build](#build).

Built for **Digitakt I (OS 1.52) on Linux Mint**. It also compiles on **macOS**
and **Windows**; see [macOS](#macos) and [Windows](#windows) for how, and for what
has and has not been tried there.

**Documentation**

- [Manual](docs/MANUAL.md) ([PDF](docs/MANUAL.pdf)) - every feature explained, with screenshots
- [Cheat sheet](docs/CHEATSHEET.md) ([PDF](docs/CHEATSHEET.pdf)) - all shortcuts, keys and mouse actions
- This README - building, file formats and how things work inside

[Build](#build) - [Layout](#layout) - [The log](#the-log) - [Troubleshooting](#troubleshooting-the-digitakt-sits-at-waiting-data)

## What it does

**Patterns**

- Step grid for eight sample tracks and eight MIDI tracks, two bars at a time,
  with **up to 128 steps** on four pages.
- Note, velocity, length, chance and sample **on every step**.
- **Multirhythms**: a length of its own for each track (Shift + Length).
- **99 patterns** behind an LED-style selector, saved as readable JSON. A new
  pattern comes in at the end of the running one.
- Undo and redo over 100 steps, with a drag counted as one.
- **Play, Stop, Record and Overdub** above the grid: play notes into the pattern
  with the keys 1-8, a MIDI keyboard, the Digitakt's trig keys or from a DAW.
- MIDI file import.

**Sound**

- Plays on its own, without a Digitakt: a local 127-slot sample pool with
  attack, decay, sustain, release, pitch and reverse per slot.
- **VST3 and LV2 instruments** on the MIDI tracks, also playable live from the
  Digitakt.
- **Groove**: swing, swing per track, timing shift per track, and cut groups.
- **Pattern chain** and four **phrase lanes** with ratchets.
- **Recording**: sample any source into a slot, or record the master and
  separate tracks to WAV.
- **Export** as WAV, or as MIDI with the groove in the note timing.
- **Ableton Link** in the three standalone versions: tempo, beat and, if you
  like, play and stop shared with Live and other Link programs.
- **Settings page** for the audio device, sample rate, buffer, levels and WAV
  format.

**Digitakt**

- Download a pattern or a whole project, and send patterns back.
- Browse the +Drive, upload and download samples, assign them to slots.
- **Remote control**: the editor as clock, playing the Digitakt's own samples.
- Play the groove into the Digitakt's live recording, as micro timing.
- **Emulated Digitakt** for when none is connected, built in: it takes patterns
  and notes like a real one and plays through the editor. Also alone, as a
  program and a VST3 (**digiemu**). You supply Elektron's OS file.
- **OS update** tab that checks the file before sending. Not tested with a real
  OS file or instrument.

Everything is reached through the menus (File, Edit, View, Tools, Window, Help),
and nearly every entry has a shortcut. `F1` lists them.

---

## The versions beside the window

### Terminal

`digitakt-tui` fits 80 x 24 characters, works on a bare Linux console with
eight colours, and falls back to ASCII where there is no UTF-8. It opens and
saves the same patterns as the window.

It does not host plugins, so M1-M8 go to the MIDI output instead (**Tools >
M1-M8 to the MIDI Output**). The +Drive browser, slot shaping, phrase lanes, chain, recording
and OS updates are in the window only.

It also works without a screen, for scripts:

```bash
digitakt-tui pattern.json --render out.wav --repeat 4
digitakt-tui 12 --midi out.mid
```

### Browser

`digitakt-web` prints an address to open, normally `http://localhost:8052`. The
sound comes from the computer it runs on, not from the browser. It covers the
same ground as the terminal version.

By default only this computer can reach it. `--lan` opens it to the network,
for a tablet for example. **There is no password**, so anyone on that network
can then change and send patterns.

The server answers only requests addressed to it by one of the names it prints,
and accepts changes only from its own page. That keeps other websites open in
the same browser from operating it. Uploaded samples are kept in
`Documents/Digitakt Patterns/Samples`. When it is stopped with unsaved
patterns, they are written to a dated `Unsaved ...` folder beside them.

### VSTi

The plugin is the whole editor. The processor owns the editor component for its
entire life and the plugin window only borrows it, so patterns play and are
saved with the project whether or not the window is open.

- **Transport**: it follows the DAW's tempo, position, play, stop and loop. Step
  1 falls on the first beat of the song. **Tools > Follow the DAW's Transport**
  switches this off.
- **MIDI in**: channels 1-8 play T1-T8 (60 is the original pitch), channels
  9-16 play the instruments on M1-M8.
- **MIDI out**: what M1-M8 play, on channels 9-16.
- **Project data** holds everything: all patterns touched, samples (by path;
  recorded takes as audio), shaping, instruments with their sounds, phrase
  lanes, chain and levels.

The Firmware tab is left out, and a Digitakt port is only opened when you choose
it, because the DAW may be using it already. It is a VST3; the older VST2 format
can no longer be licensed.

### Ableton Link

**Tools > Ableton Link** (`Ctrl+K`) in the window, terminal and browser
versions. The engine treats Link like a DAW's transport: it asks for the
position at every audio block, corrected for the output latency, and Play waits
for the next bar of the session. While Link is on, the tempo field shows and
sets the session's tempo, and the pattern's own tempo stays as it is.

The plugin has no Link, because the DAW it follows does that already.

Link finds other programs by multicast on UDP port 20808. If nothing shows up,
look at the firewall: `sudo ufw allow 20808/udp`.

---

## Hardware requirements

| Version | Processor | Memory of the program | Computer |
|---|---|---|---|
| Terminal | 64-bit x86 or ARM, or 32-bit ARMv7, from 1 GHz | 11 MB | 512 MB RAM, no graphics |
| Browser | the same | 10 MB | 512 MB RAM. The page itself can be open on another device |
| Window | any dual core of the last ten years | 30 MB | 1 GB RAM, X11 or XWayland, 1180 x 760 pixels |
| VSTi | as the DAW needs | about as the window | as the DAW needs |

Add 12 MB for each minute of samples in the pool, twice that for slots with
shaping. Hosted plugins come on top, and usually need more than everything else.

Building takes more than running: about 700 MB of free memory per compiler for
the terminal and browser versions, 1.6 GB for the window and the VSTi. `build.sh`
starts only as many compilers as fit.

Measured on one 2.1 GHz Xeon core, playing at 48 kHz with a buffer of 512:

| | CPU stopped | CPU playing |
|---|---|---|
| Terminal | 0.6 % | 0.9 % |
| Browser | 0.2 % | 0.6 % with a page open |
| Window | 0.4 % | 0.8 % |

### Raspberry Pi

The terminal and browser versions suit a Raspberry Pi with Raspberry Pi OS Lite.

| Model | Terminal and browser | Notes |
|---|---|---|
| 5, 500 | yes | No headphone socket: HDMI, USB sound card or the Digitakt itself |
| 4, 400 | yes, recommended | 1 GB is enough. 2 GB or more to build the window too. The 400 has no headphone socket |
| 3 B, 3 B+, 3 A+ | yes | 1 GB (3 A+: 512 MB, one USB port) |
| Zero 2 W | yes, the smallest | 512 MB. No headphone socket, one USB port. Better not built on the board itself |
| 2 B | should | 32-bit system for the first revision |
| Zero, Zero W, 1 | not recommended | One slow core, and an older processor type that was never tried |

What this rests on: both versions and the tests were compiled for 64-bit ARM and
32-bit ARMv7 and run in an emulator. Pattern files come out identical to the
PC's, and the sound is the same to within rounding. **No real Raspberry Pi was
used**, so speed is an estimate: the engine needs 0.1 % of a Xeon core with all
16 tracks full, and even a Zero 2 W, at a tenth to a fifteenth of that speed,
should stay below 5 %. The window was not compiled for ARM.

To see what your own machine does:

```bash
./build.sh bench
dist/dtk-bench
```

It runs the engine without a sound card. "At worst" should stay well under 50 %.

For the least trouble with sound:

- Use a USB sound card, or the Digitakt itself over USB. The headphone socket of
  the older models works but is noisy.
- Start with a buffer of 512, and go down to 256 or 128 while it stays clean.
- If it crackles, allow the sound a higher priority than everything else. The
  program asks for it by itself, but Linux has to permit it. This does so after
  the next login:

  ```bash
  echo '@audio - rtprio 90' | sudo tee /etc/security/limits.d/audio.conf
  sudo usermod -aG audio $USER
  ```

- For a board without a screen, start `digitakt-web --lan` and open the address
  it prints on a tablet or PC. There is no password.
- A Zero 2 W builds slowly because it has to swap. Build on a Pi 3, 4 or 5 with
  the same 64-bit system and copy `dist/digitakt-tui` and `dist/digitakt-web` over.

---

## Undo, groove and probability

These three came from reading [Boutique](https://github.com/marcel-weiss/Boutique),
a macOS step sequencer with a well-worked-out take on each of them. What was
worth taking was the *design*, not the code - it is Swift and SwiftUI, so all
of this is a port rather than a copy.

### Undo and redo

`Ctrl+Z` and `Ctrl+Shift+Z`, or the Edit menu. Previously every edit was
final, which is a poor trait in a step editor.

Two details are lifted directly from Boutique's `UndoHistory`, and both earn
their place:

**Pre-state semantics.** The snapshot is taken *before* a mutation, not after.
Undo then means "put it back" without the caller having to reason about
ordering, which is where undo implementations usually go wrong.

**Coalescing.** Changes arriving within 300 ms share one undo step, so dragging
across sixteen steps is one undo rather than sixteen. Undo also ends the
current window, so the next edit starts a fresh step instead of merging into a
gesture you have already stepped out of.

The history holds 100 steps and is cleared when a different pattern is loaded -
an undo across that boundary would be meaningless. A step carries the pattern
as its encoded bytes, which is exact by construction.

### Groove

**Edit > Groove...** opens swing in three layers, the arrangement Boutique
uses:

| | range | applies to |
|---|---|---|
| Pattern swing | 50-75 % | odd steps of every track |
| Per-track override | 50-75 % | odd steps of that track |
| Per-track shift | 0-60 ms | *every* step of that track |

50 % is straight; 75 % pushes an off-beat halfway to the next step. A shift
moves a whole track, which is how you get one part leaning late without
touching its subdivision.

One function computes the delay and everything calls it. That is the point of
Boutique's `GrooveTiming`, and it is why the hit you hear locally and the note
sent to the instrument land at the same moment rather than drifting apart.

A delay is clamped to 90 % of a step, so a swung event can never cross into the
following one and arrive out of order. Swing is only ever a delay: the step
grid stays straight, which keeps the playhead honest - swung hits sound behind
it, as they do in a DAW.

### Trig probability

Right-click a step: 100 / 75 / 50 / 25 / 10 %. Probability shows as dots along
the top of the cell, and only when it is not 100 %. `p` and `P` change it in
steps of 5 %.

A lost roll is simply not a trig - nothing fires. Live, every pass rolls again.

### What these do *not* do

**They are not written into the pattern.** The Digitakt has swing and trig
conditions of its own, but the byte offsets for them inside a dump are not
identified - they are still inside the per-step arrays this project carries
verbatim as `unk_*`. Writing a guess there would corrupt the pattern, and
byte-exactness is the property the whole project rests on.

So these settings are the editor's, stored in a plain-text `.groove` file
beside the `.syx`:

```
beat.syx          <- unchanged, byte-exact
beat.syx.groove   <- swing, shifts and probability
```

They shape **local playback and what Drive sends over MIDI** - so on a
connected instrument they are audible in real time, because the editor is the
clock. They do not change what the instrument stores. The sidecar is written on
save and read on open; a default groove writes no file at all.

If those offsets are ever identified - the Probe view exists for exactly that -
this becomes a mapping rather than a rewrite.

### Beat zones

The step grid shades alternate bars and labels bar starts (`BAR 1`, `BAR 2`),
numbering steps absolutely - 1, 2, 3 ... 128 - with the beat starts drawn
brighter. Reading column 43 off a flat run of identical cells was
guesswork; this is Boutique's "Beat-Zonen" idea and it costs nothing.

An earlier attempt numbered beats 1-4 inside each bar, which put a "4" next to
a "14" and read worse than the flat run it replaced.

### Cut groups

Each audio track picks a cut group in the Groove panel: **Own** (the default -
a new trig on that track cuts its own previous one), **Off** (hits pile up and
ring together), or **Group 1-4** (any trig in the group silences every other
track in it). A closed hat in group 1 with an open hat beside it is the whole
reason this exists.

Like swing, cut groups live in the sidecar: they shape local playback, not the
dump.

---

## Instruments on the MIDI tracks

The Digitakt's eight MIDI tracks send notes to external gear and make no sound
of their own, so offline they were simply silent. The **Instruments** tab hosts
one VST3 or LV2 instrument per MIDI track: M1-M8 are then sequenced by the same
trigs, with the same note and velocity data, and mixed into the same output as
the sample tracks.

Scan once - the plugin list is remembered in
`~/.config/digitakt-editor/plugins.xml`. Only plugins that declare themselves
instruments are offered, because an effect cannot be sequenced from a MIDI
track. Double-click a track to open its plugin editor; plugins without an
editor of their own get JUCE's generic parameter view.

Each editor sits in a window with minimise and close buttons
(`Source/PluginWindow.h`). The editor draws that frame itself, so it is there
under every window manager, and it stays on the screen when a plugin is taller
than that. Closing it never stops the sound. `Ctrl+H` hides all of them and brings
them back.

On Linux the usual search paths are `~/.vst3` and `/usr/lib/vst3`, and `~/.lv2`
and `/usr/lib/lv2`.

### Playing the instruments from the Digitakt

Turn on **Play these from the Digitakt's MIDI tracks** and the machine's own
MIDI tracks drive the plugins live: notes, CC, pitch bend and aftertouch all
pass through. Set the channel M1 sends on (M2 is the next one up, through M8)
to match `MIDI CONFIG > CHANNELS` on the instrument.

Live input is not limited to one note per step the way the sequencer grid is -
play chords on the Digitakt and the plugin gets them. Incoming MIDI is handed
straight to a `MidiMessageCollector` on the MIDI thread and consumed by the
audio thread at the right sample offsets, so timing survives rather than being
quantised to the audio block.

### Resampling an instrument into the Digitakt

Digitakt OS 1.20 added class-compliant USB audio, which is **two inputs as well
as two outputs**. Audio arriving from the computer is mixed into Main, and the
Digitakt can sample Main - so a hosted instrument can be recorded straight into
one of the eight audio tracks:

1. Digitakt: `SETTINGS > SYSTEM > USB CONFIG` = **USB AUDIO/MIDI**. Plain
   USB MIDI carries no audio, and this needs OS 1.20 or later.
2. Open **File > Settings...** and pick the Digitakt as the output device. The panel
   says whether the current output looks like a Digitakt. If you hear nothing,
   check the USB level under `SETTINGS > AUDIO ROUTING`.
3. Turn **Sample tracks to the output** off, so only the instrument reaches the
   machine. This silences voices already sounding, immediately - a ring-out
   would land in the recording.
4. Digitakt: `SAMPLING`, set `SOURCE` to **MAIN L+R**, arm and play.

The Digitakt's analog `INPUT L/R` jacks are *not* routed to Main over USB -
they are only audible while monitoring them for sampling. Audio from the
computer is, which is why `MAIN L+R` is the source that works here and
`IN L+R` is not.

Instrument audio and sample audio are separately mutable for exactly this
reason; one toggle is not enough.

### Limits

The grid stores one note per step per track, so the *sequencer* drives a MIDI
track monophonically even when the instrument is polyphonic - a retrig releases
the held note first. Live playing from the Digitakt has no such limit.

The plugin rack is local playback: nothing about it is written into the
pattern, and it does not change what the Digitakt's own MIDI tracks send to
your hardware.

Loading a plugin takes the rack's lock on the message thread, while the audio
thread only ever try-locks it. A load in progress therefore costs a few
milliseconds of plugin silence rather than an audio dropout.

Two details that are easy to get wrong and crash on real plugins:

**Channel count.** `processBlock` must be handed
`max(total inputs, total outputs)` channels, which for an instrument is often
more than two - multi-out and sidechain buses are common. A plugin can also
change its bus layout when one of its settings changes, so the requirement is
rechecked every block. If the scratch buffer is too small the slot is skipped
for that block, because processing anyway would write past the end of it.

**Editor lifetime.** `createEditorIfNeeded` returns the *same* editor object
every time, so there is exactly one window per slot: a second owning window
would delete the same editor twice. Closing a window destroys it rather than
hiding it, which is what tells the plugin its editor is gone, and a slot's
window is closed before that slot's plugin is replaced or cleared.

---

## Remote control

There is no protocol for live-editing a pattern that is already running on the
Digitakt - dumps move whole patterns, not single trigs. So live editing is
solved the other way round: **the editor becomes the master clock and plays the
instrument's own samples over MIDI**. Toggle a trig in the grid and the Digitakt
plays it on the next pass. Nothing is uploaded and no slot is overwritten.

The **Remote** tab keeps three things apart, because they carry very different
risk:

| | What it does | Writes to the machine? |
|---|---|---|
| **Drive** | clock, start/stop, trigs as notes on the track channels | no |
| **Follow** | a program change when the pattern slot changes | no |
| **Auto-send** | uploads the edited pattern to its slot after you stop typing | **yes, overwrites it** |

Auto-send is off by default and asks once before it is armed, because after
that it overwrites that slot on every edit with no further prompting. Point the
Slot field at a scratch pattern first. For live work, Drive is the better tool
anyway - the instrument stores what it receives, but a pattern that is already
playing may not pick up an uploaded change until you reselect it.

**On the Digitakt:** `SETTINGS > MIDI CONFIG > SYNC` - turn on CLOCK RECEIVE and
TRANSPORT RECEIVE, plus PROG CH RECEIVE for pattern changes. In
`MIDI CONFIG > CHANNELS` set TRACK 1-8 to consecutive channels starting at the
one set in the panel. The machine will not run from an external transport
without clock, so turning clock off makes start and stop do nothing.

Program changes 0-127 select patterns 1-128. They go out on channel 14, the
Digitakt's auto channel, which PROGRAM CH IN uses unless you change it. The
instrument **queues** the change until the current pattern ends, so send it a bar
early.

**No CC parameter map is shipped.** Published CC tables for the Digitakt II do
not necessarily hold for the Digitakt I, and a map that looks authoritative but
is wrong is worse than none. The CC sender is deliberately raw - channel,
number, value - so check your model's manual for the number you want.

---

## Standalone mode

Nothing here needs the instrument. Open or create a pattern, drop audio files
onto the **Sample pool** tab, and press Play above the grid, or `F5`.

The pool mirrors the Digitakt's 128 slots. A pattern refers to slots by number,
so the pool is what gives those numbers meaning locally. Slots the loaded
pattern actually reaches for are highlighted in green, which makes it obvious
what you still need to fill. Drop a file onto a slot to load it there; drop
several and they fill the free slots from that point. Double-click to audition.

Playback follows the instrument rather than inventing its own behaviour:

- eight audio tracks, each **monophonic** - a new trig steals that track's
  voice, as the Digitakt does
- a step's **sample p-lock** overrides which slot fires, so the sample
  sequencer is audible, not just editable
- **NOTE** transposes the sample, with 60 as original pitch
- **VEL** scales gain and **LEN** gates the voice in steps
- the grid is sixteenths, so a step is `60 / bpm / 4` seconds

A playhead follows the sequence across the grid. Loop is on by default; turn it
off and the pattern plays once and stops.

**File > Settings...** has the device chooser, if the default output is not what you want.
If no output can be opened at all, everything else still works - editing, MIDI
import, and talking to the Digitakt - and pressing Play says so.

The audio thread never touches the pattern data. Edits are published as a small
plain-data snapshot into a ring of buffers with an atomic index, so you can edit
while it plays without locks, allocation or dropouts.

---

## The emulated Digitakt

With no Digitakt connected there are two ways to work: standalone, as above, or
with an emulated one. It is built into every version of the editor, and it can
also be built alone, as a program or as a VST3 instrument called **digiemu**. It
is written in C++ and runs the Digitakt's own operating system; nothing else has
to be installed.

**The operating system is Elektron's and is not included.** Download it from the
Digitakt's support page on elektron.se; it is a `.syx` file. It is asked for
once, and all versions on one computer share it:

| | |
|---|---|
| Window | **File > Settings... > Emulator**: choose the folder the file is in. With several versions there, pick one from the list. Or **Tools > Emulated Digitakt**, which asks for the file the first time |
| Terminal | The same entries, or `digitakt-tui --digitakt-os FILE`, which may also be the folder |
| Browser | **Tools > Emulated Digitakt...**, or `digitakt-web --digitakt-os FILE` |
| digiemu | It asks when it starts |

The first start takes a few seconds, later ones about one. OS 1.53 and 1.54 have
been tried. Another version may work or not.

**Changing the OS** (**CHANGE OS** on its front): projects and samples on the
+Drive stay, but the Digitakt starts again from there, so save your project on it
first. Every OS you have added is kept, and a DAW's project opens with the one it
was saved with until you change it there.

### In the editor

**Tools > Emulated Digitakt** switches it on and shows its front; so does
choosing **Emulated Digitakt** as MIDI output. Both directions are then
connected. Closing its window switches it off (terminal and browser: **Switch
Off**). It is only offered while no real Digitakt is connected. If you plug one
in while the emulated one runs, that one goes on until you choose the other.

| | |
|---|---|
| In step with the editor | from the moment it opens, see below |
| Send | takes the pattern's samples along, and needs no menu on the Digitakt, see below |
| Works like on the real one | Receive, Download, and its notes play your instruments |
| Sound | joins the editor's master, so it can be recorded to a file and sampled |
| +Drive samples tab | works over USB only, so it gets no answer here |
| In the editor's own VSTi | not offered; put digiemu on a track beside it |

**Send brings the samples too.** **Tools > Send to Digitakt** writes the samples
the pattern uses onto the +Drive, puts them into the open project's sample slots
of the same numbers as in the pool, then sends the pattern. That takes a second or
two, also while it plays. What is in that pattern and in those slots is replaced;
a sample that is there already is not written again. SYSEX RECEIVE is not needed.
Save the project on the Digitakt to keep all this. A real Digitakt gets only the
pattern this way: its samples go through the **+Drive samples** tab.

**It follows the editor without any setting.** As soon as it is on, it gets:

| | |
|---|---|
| Clock | always, so it shows the editor's tempo even while nothing plays |
| Start and stop | with the editor's. If that plays already, it comes in when the pattern begins again |
| Trigs of T1-T8, notes of M1-M8 | on channels 1-8 and 9-16, as it is set from the factory |
| Program changes | when the Slot field or the chain moves on. Once it has been stopped it changes with the next start. Turn on PROG CH RECEIVE on it for that (SETTINGS > MIDI CONFIG > SYNC), which is off from the factory |

It plays inside the editor's audio block: what the sequencer sends is heard 2 ms
later, together with the editor's own samples. The **Remote** tab shows all this
and can switch it off one by one (terminal and browser: **Drive the Digitakt
Live**). Two things can sound twice: its own pattern runs along with the trigs
from the editor, so with the same pattern on both sides untick **Send trigs as
notes**; and the editor's own samples go on unless you untick **Also play the
local sample pool**.

It does not work the other way round: PLAY on its front starts only the
Digitakt, at the editor's tempo.

In the terminal the display is drawn with characters, in 80 x 24 with Braille
dots and from 130 x 41 on twice as big. The bare Linux console has no Braille and
needs the big one. The keys are listed under it: `1`-`8` and `q`-`i` are the
steps, `x` is FUNC and waits for the key after it, `F1`-`F10` are the pages, and
`Esc` goes back to the pattern.

### digiemu alone

```bash
./build.sh digiemu-standalone     # dist/digiemu
./build.sh digiemu-vst            # dist/digiemu.vst3; --install puts it into ~/.vst3
```

| | |
|---|---|
| Keys and knobs | Click. Drag or scroll a knob, click it to press it. Shift-click or right-click holds a key down, `Esc` lets go of all |
| From the keyboard | see below |
| MIDI | In a DAW from the track, in the program from the port chosen under **Options**. As on the real one, channels 1-8 play the tracks |
| Tempo | In a DAW it follows tempo, start and stop. It always begins its pattern from the front, so it waits for the next bar. The parameter **Follow the DAW** switches that off |
| What is saved | In a DAW everything, samples included, in the DAW's project: every instance is a Digitakt of its own. The program goes on where it was closed |
| Audio inputs | For sampling. The program mutes them at first, against feedback, and says so in a yellow bar: **Settings...** there switches them on. In the VST3 the input is there but off until the DAW switches it on |
| Sample rate | 48 kHz inside. At other rates it is converted, 2 ms later |

**The keyboard holds keys**, here and in the editor's window of it: a key on the
Digitakt is down as long as yours is. So hold `F` and click PLAY, or hold `4`
and drag knob A for a parameter lock.

| | |
|---|---|
| `F` `P` `B` `T` | FUNC, PTN, BANK, TRK |
| `M` `R` `S` `Space` | TEMPO, REC, STOP, PLAY |
| `1`-`8`, `Ctrl`+`1`-`8` | steps 1-8, steps 9-16 (macOS: `Cmd`, browser: `Shift`) |
| `Enter`, `Backspace`, arrows | YES, NO, arrows |

In a DAW this works only if the DAW passes its keys on to plug-ins.

The program and the editor share one Digitakt, so only one of them can have it
on at a time.

### Samples

**The factory samples are missing**, as Elektron's file does not contain them:
the factory patterns are there but silent until you give them samples. **LOAD
SAMPLES** on the front, or dropping files on it, puts audio files into the
folder `incoming` on its +Drive, while it runs. Then put them into the project as
on the real one, under SETTINGS > SAMPLES. From the editor, **Send** does both.

### What it needs, and what it cannot do

It takes about 40 % of one core on the slow server it was developed on, in any
block size. It has not been run on a Raspberry Pi. USB, Overbridge and OS updates
are not emulated.

Its files are in `~/.config/digitakt-editor/digitakt` (macOS:
`~/Library/Application Support/digitakt-editor/digitakt`, Windows:
`%APPDATA%\digitakt-editor\digitakt`): the OS, the +Drive with all projects and
samples, and where it was. Delete that folder to start over.

**From an older version of this editor:** the emulator used to be a Python
program in the folder `emulator` beside it. That is no longer used and can be
deleted. Its projects are not taken over; download them into the editor with the
old version first if you need them.

**What was tested, with OS 1.53 and 1.54 on Linux:** the processor against another
emulator with some ten thousands of random instructions; the +Drive's format
byte for byte against digiemu's; patterns with their samples sent from the editor
to it while it runs, heard, and read back; downloads; its clock at several tempos; the VST3 in a test host at
44.1, 48 and 96 kHz with saving and loading. It has not been tried in a real DAW
or with a real sound card. On Windows and macOS it has only been compiled.

OS 1.53 damages a free piece of its own memory at its very first start, when it
unpacks 512 KB into 256 KB. A real device forgets that with the next power-on, so
the setup switches the emulated one off and on once.

---

## Build

```bash
./build.sh window    # the window ("x11" means the same)
./build.sh tui       # for the terminal
./build.sh web       # for the browser
./build.sh vsti      # the VST3 instrument
./build.sh all       # all four
./build.sh digiemu-standalone   # only the emulated Digitakt
./build.sh digiemu-vst          # the same as a VST3 instrument
./build.sh bench     # a test of how much of this machine it needs
./build.sh docs      # the manual and the cheat sheet as PDF
```

This is for Linux and macOS. On Windows it is `build window` and so on.

The results land in `dist/`. Several can be named at once, as in
`./build.sh tui web`. The script checks for missing packages first and prints
the `apt` line that installs them.

| Option | Effect |
|---|---|
| `--clean` | Start over instead of building only what changed |
| `--install` | Also copy the VST3 and the programs to where the system looks for them; on Linux the windowed ones get a menu entry with the icon |
| `--tests` | Also build and run the tests |
| `-jN` | Compilers at once. Without it, one per processor, or fewer when memory is short |

Each version has a build folder of its own (`build-x11`, `build-tui` and so on),
so building one never disturbs another. JUCE (~200 MB) and Ableton Link are
downloaded once and shared. To use copies you already have, set `JUCE_PATH` and
`LINK_PATH`.

### Packages on Linux

For every version on Linux Mint / Ubuntu:

```bash
sudo apt install build-essential cmake git pkg-config libasound2-dev
```

The terminal version also needs:

```bash
sudo apt install libncurses-dev
```

The window and the VSTi also need:

```bash
sudo apt install libx11-dev libxext-dev libxinerama-dev libxrandr-dev \
     libxcursor-dev libxcomposite-dev libfreetype-dev libfontconfig1-dev
```

`digitakt-tui` and `digitakt-web` are compiled without any graphics module, so
they need none of these last packages, neither to build nor to run.

### macOS

Needs macOS 11 or newer, Apple's compiler and CMake:

```bash
xcode-select --install
brew install cmake
./build.sh all --install
```

The app goes to `~/Applications`, the VST3 to `~/Library/Audio/Plug-Ins/VST3`,
and the terminal and browser versions to `~/.local/bin`. `--universal` builds for
Apple silicon and Intel in one. The window also hosts Audio Units.

- Shortcuts use Command instead of Ctrl. Hiding the instrument windows is
  Shift+Command+H, because Command+H hides the whole program.
- macOS asks for the microphone the first time something is recorded.
- A program built on another Mac is held back until you allow it:
  `xattr -dr com.apple.quarantine "Digitakt Pattern Editor.app"`.

### Windows

Needs Windows 10 or newer, [Git](https://git-scm.com/download/win), and Visual
Studio 2022 or newer with **Desktop development with C++**. The free *Build Tools
for Visual Studio* are enough, and bring CMake along. In a normal command prompt:

```bat
build all
build vsti --install
```

`build` alone lists everything. `--install` copies the programs to
`%LOCALAPPDATA%\Programs\Digitakt Pattern Editor` and the VST3 to
`%LOCALAPPDATA%\Programs\Common\VST3`, which needs no administrator. If your DAW
does not look there, copy it to `C:\Program Files\Common Files\VST3`.

The programs need nothing else installed. The terminal version uses PDCurses,
which is downloaded and compiled in; run it in Windows Terminal or the normal
console, 80 x 24 or larger.

### What differs from Linux

- Patterns go out through the system's MIDI port, which cannot confirm that they
  arrived. The confirmed way uses ALSA, so it exists on Linux only.
- The OS update tab cannot send. Use Elektron Transfer, which exists for macOS and
  Windows.
- Instrument windows have the system's own frame.
- JUCE is 8.0.14 there and 8.0.4 on Linux, because today's Xcode and Visual Studio
  need the newer one.

**What has been tried.** There was no Mac and no Windows computer:

| | Windows | macOS |
|---|---|---|
| Our own source files | all compile | all compile (Apple silicon) |
| Finished programs | all four built with a cross-compiler, not with Visual Studio | not built: that needs Apple's own files |
| Tests | all 16 suites pass in Wine | not run |
| On screen | terminal and browser versions work in Wine. The window opens and draws, without lettering, because JUCE shows no text in Wine | not seen |
| Sound, MIDI, a Digitakt, a DAW | not tried | not tried |

If the build stops with an error on a real machine, the first lines with `error`
in them are what is needed to fix it.

### On GitHub, without a Mac or Windows machine

`.github/workflows/build.yml` builds and tests all four versions on Linux, macOS
and Windows whenever the project is pushed to GitHub. The finished programs are
under *Artifacts* on the page of the run. It has not been run yet.

### Manual and cheat sheet

`./build.sh docs` makes `docs/MANUAL.pdf` and `docs/CHEATSHEET.pdf` from the
Markdown files beside them. It needs pandoc and a Chromium-based browser, and no
compiler:

```bash
sudo apt install pandoc chromium
```

Chrome, Brave, Edge and Vivaldi work as well as Chromium. On Ubuntu the package
is called `chromium-browser`. Edit the text in the `.md` files, the look in
`docs/style`. For only one of the two, use `Tools/build-docs.sh manual` or
`Tools/build-docs.sh cheatsheet`.

The build stops if a picture is missing or a link leads nowhere, and says so if
the cheat sheet outgrows its two pages. The screenshots in `docs/images` are not
made by it; replace them by hand when the interface changes.

### With CMake directly

Plain CMake still works and builds the window with its tests:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

The switches are `DTK_BUILD_X11` (on), `DTK_BUILD_TUI`, `DTK_BUILD_WEB`,
`DTK_BUILD_VSTI` (off), `DTK_BUILD_TESTS` (as X11) and `DTK_LINK` (on).

---

## Using it

### The menus

| Menu | What is in it |
|---|---|
| **File** | New, Open, Save, Save As, Save as Pattern NN, Import MIDI, Export MIDI, Export WAV, Settings (`Ctrl+,`), Quit |
| **Edit** | Undo, Redo, Groove |
| **View** | The eight tabs (`Ctrl+1` to `Ctrl+8`) and the four step pages (`Alt+1` to `Alt+4`) |
| **Tools** | Play (`F5`), Record Notes, Overdub Notes, Loop, Ableton Link (`Ctrl+K`), Download, Receive, Send, Probe, Emulated Digitakt |
| **Window** | Minimise, Full Screen (`F11`), Default Size |
| **Help** | Keyboard Shortcuts (`F1`), Show Log File, About |

Play, Download, Receive and "Play into the device" turn into the entry that
stops them while they run. The file name and the star for unsaved changes are
in the window title.

```bash
"./Digitakt Pattern Editor"              # empty pattern
"./Digitakt Pattern Editor" mine.syx     # open a file directly
```

### Settings

**File > Settings...** (`Ctrl+,`) holds everything about sound. It stays open
beside the main window, so you can change things while a pattern plays.

- **Audio device**: driver, output, input, channels, sample rate and buffer
  size, with a test tone. The line below shows the rate, latency, CPU load and
  dropouts. **Look for new devices** finds an interface plugged in later.
- **Levels**: master volume, and the sample tracks and instruments on or off.
  The two switches are the ones on the Instruments and Remote tabs. They are
  not remembered, so the editor never starts up silent.
- **WAV files**: sample rate for Export WAV, and the bit depth for exports and
  recorded stems. Stems are written at the audio device's own rate.

The Digitakt works at 48000 Hz, so that is the rate the editor picks when
nothing else has been chosen and the device offers it. At any other
rate samples are converted while playing, and recordings are converted back to
48000 Hz before they go into the sample pool.

Everything is remembered in `~/.config/digitakt-editor/settings.xml`.

**Ports** are detected automatically: any MIDI device whose name contains
"digitakt" or "elektron" is selected on launch, and the list re-scans every
two seconds so hot-plugging works. On the Digitakt set
`SETTINGS > SYSTEM > USB CONFIG > USB MIDI` first.

**Download** is the easy direction: it *asks* the machine to send, so there is
nothing to press on the Digitakt. Choose a single pattern (1-128) or the whole
project. The dump protocol has request messages alongside the responses - same
envelope, empty payload - and this sends them.

A whole-project download also brings the **sample pool**, which is what you
need before you can assign +Drive samples to slots. It sends all 128 patterns,
so it takes a minute. There is no end-of-transfer marker in the protocol: the
project settings always arrive last, so that message ends the transfer, with an
idle timeout as a fallback so a stalled download keeps whatever arrived.

**Receive** is the manual alternative, for cases where the machine will not
answer a request: it listens while you trigger the dump yourself
(`SETTINGS > SYSEX DUMP > SYSEX SEND > PATTERN > YES`), then choose
**Tools > Stop Receiving and Load**.

Both directions need `INPUT FROM` **and** `OUTPUT TO` set to include USB - a
download has to send a request and hear the answer.

**Send** puts the device instructions in the confirmation dialog, because
getting the order wrong is the usual reason a transfer silently does nothing:
the Digitakt must already be at `WAITING DATA` under
`SETTINGS > SYSEX DUMP > SYSEX RECEIVE > PATTERN`.

**Import MIDI** quantises a Standard MIDI File onto the step grid, mapping
channel *n* to track *n*. It reports what it had to drop rather than hiding it
— notes past the pattern end, and notes colliding on a step already in use,
since the sequencer holds one trig per step per track.

### The grid

All keys and mouse actions are on the [cheat sheet](docs/CHEATSHEET.md).

Click or drag to toggle trigs. Blue is a plain trig; amber means it carries a
note lock. Fill height shows velocity, so dynamics read at a glance without
opening the inspector. Steps past the pattern length are dimmed. Audio tracks
show their sample slot next to the label. Click that
number to choose another sample for the whole track, or press `t` / `T`. A
step's own sample (`s` / `S`) goes before it.

| key | action | key | action |
|---|---|---|---|
| arrows | move | `space` | toggle trig |
| `n` / `N` | note down / up | `v` / `V` | velocity down / up |
| `p` / `P` | chance down / up by 5 % | right-click | chance presets |
| `l` / `L` | length down / up | `c` | clear this step's locks |
| `s` / `S` | sample slot of the step down / up | `d` | remove the sample lock |
| `t` / `T` | sample slot of the track down / up | `C` | clear track |
| `1`-`8` | play T1-T8 | `r`, `o` | record, overdub |

### Recording notes

**Record** and **Overdub** write what is played into the steps while the pattern
runs. With Record a track starts over empty at the first note played on it; with
Overdub notes are added. A take is one step of undo.

- A note goes to the step that sounds nearest to it, with the track's swing,
  shift and own length. The output delay the sound card reports is taken off.
- It is written once its step has gone by, so a note played a little early does
  not sound twice.
- From a Digitakt, trig keys arrive when `PORT CONFIG > TRIG KEY DST` is INT+EXT:
  on the auto channel (14) the note names the track, with OUTPUT CH = TRK CH the
  channel does. Notes its M tracks send from the same pattern are left out.
  Any other MIDI input plays the selected track.
- In the browser the way through the network comes on top and is not allowed for.

### Uploading samples

The **+Drive samples** tab lists the drive. Drop audio files onto it, or use
Upload samples. Before anything is sent you get a confirmation showing total
size and exactly which conversions were applied:

```
Upload 3 samples (412 KB) to /drums?

Conversions applied:
  break_140: 2 ch -> mono, 44100 -> 48000 Hz
  vocal_chop: peaks clipped
```

Select one or more samples and press **Download** to pull them off the drive
and save them as 16-bit mono WAVs. Existing local files are never overwritten -
a second copy becomes `name (2).wav`. Folders are not walked recursively; select
the files you want. Transfers run at MIDI speed, so a long sample is not quick.

Double-click a sample to assign it to one of the project's 128 pool slots.
Pool slots reference samples by **content hash and size, not path**, so the
link survives moving the file around the +Drive - and re-uploading a deleted
sample silently repairs it.

Assigning to a slot needs the project settings dump, which a pattern dump does
not contain. Receive a whole project if you want to edit the pool. Sequencing
sample slots from the Pattern tab needs nothing extra - a pattern only stores
the slot number.

**Probe** diffs the loaded pattern against a `.syx` on disk and labels every
changed byte by structure and field. That's how the per-step lock map was
worked out, and how you verify it: dump a pattern, change one thing on the
device, dump again, compare.

---

## Confidence

| Field | Confidence | Basis |
|---|---|---|
| 7-bit codec, checksum, envelope | **Certain** | Port of elk-herd; round-trip tested |
| Struct offsets and versions | **Certain** | From elk-herd, generated from Elektron's headers |
| Trigs, sample-slot p-locks | **Certain** | elk-herd decodes these |
| Tempo, pattern length | **High** | Blank reads 14400/120 = 120 BPM and 0x0010 = 16 steps |
| Per-step note, length | **High** | Array defaults 0x3C and 0x0E match the track default block `3c 64 0e` |
| Per-step velocity | **Medium** | Correct by field order, but 0xFF in every blank, so no distinctive default confirms it |
| Eight other per-step arrays | **Unknown** | Preserved exactly, never interpreted |
| +Drive API: dir ops, file transfer | **Certain** | Port of elk-herd's message definitions |
| Sample slot p-locks | **Certain** | elk-herd decodes these; encoding is the inverse |
| Dump request messages | **Certain** | Byte-exact against elk-herd's builder and the Python port |
| OS build to storage version table | **Certain** | elk-herd's `digitaktVersions` |
| Program change 0-127 = pattern 1-128 | **Certain** | Digitakt manual |
| Per-track MIDI channels, clock required | **Certain** | Digitakt manual |
| USB audio in is mixed to Main, and Main is samplable | **High** | Elektron OS 1.20 notes and the manual's sampling sources |
| Digitakt I CC numbers | **Not shipped** | Published tables cover the DT II; the CC sender is raw |
| Bulk SysEx needs rawmidi on Linux | **High** | JUCE's sequencer path discards the ALSA error code |
| Slot numbering (1-based, 0 = none) | **High** | Matches elk-herd's default-kit check; affects local playback only |
| Following a DAW and Link | **High** | Tested to the sample with a simulated DAW, and with two Link programs on one machine; not with Live or a real DAW |
| +Drive sample file format | **Certain** | Port of elk-herd's `prepSamples` |

Verify velocity with Probe before trusting it: dump a pattern, put a velocity
p-lock on one step, dump again, and check the diff names `lock:velocity`
rather than one of the `unk_*` arrays.

---

## Layout

```
Pattern format and files (no JUCE unless noted)
  DigitaktCore         pattern format, sample-lock lanes, steps 65-128
  BlankData            blank patterns v0-v9, generated
  PatternJson          the JSON pattern files (JUCE)
  TrackLengths         PER TRACK lengths between a dump and the groove
  Groove               swing, shift, chance, cut groups, track lengths, sidecar
  UndoHistory.h        snapshot undo that merges drags

Sound
  SamplePool           127 local slots, lock-free for the audio thread
  SampleProcessing     ADSR, varispeed pitch, reverse (no JUCE)
  SequencerEngine      sequencer, voices, clock and notes to the Digitakt
  PluginRack           one hosted instrument per MIDI track
  PluginWindow         the window around its interface
  PatternChain         the chain and its position (no JUCE)
  PhraseLanes          phrase lanes, ratchets, truncation (no JUCE)
  PatternRenderer      offline render, shared with the live engine
  GrooveMidi           groove to MIDI notes, micro timing, MIDI file writer
  Recorder             capture, trimming, rate conversion, stem names (no JUCE)
  RecordController     the engine's audio tap and the stem writers
  LinkSync             Ableton Link as a clock for the engine
  LiveRecorder         notes played by hand, into the steps
  SoundSettings        settings.xml, shared by the standalone versions

Digitakt
  DigitaktMidi         device I/O and MIDI file import
  RawMidiOut           ALSA rawmidi bulk output (the reliable path)
  DumpRequester        requests patterns and whole projects
  ElektronApi          +Drive protocol: folders, file transfer (no JUCE)
  ApiClient            requests, timeouts, upload queue
  SampleImport         audio file to mono 48 kHz to +Drive format
  MidiOut.h            a MIDI port, or the emulated Digitakt in its place
  EmulatorLink         the emulated Digitakt in the editor: MIDI and sound
  EmulatorSend         a pattern with its samples for the emulated Digitakt
  EmulatorSettings     File > Settings > Emulator
  AppIcon.h            the icon on the windows; the files are in Assets/

The emulated Digitakt (Source/Digiemu)
  Cpu                  the ColdFire processor (no JUCE, like the next four)
  Machine              the board around it: timers, DMA, serial, audio, card
  Card, Drive          the memory card and the +Drive's file system
  Archive.h            saving and loading its state
  Digitakt             the whole instrument: OS file, keys, display, sound
  EmulatedDigitakt     runs it: files, thread, sample rates, samples
  PanelComponent       its front
  Plugin               digiemu as a VST3 and a program
  Firmware             checks an OS file before it is sent (no JUCE)

Window and VSTi
  Main, MainComponent  start, window, tabs, step line
  Plugin               the VST3 around MainComponent
  PluginState          everything, in and out of a DAW's project
  AppMenu.cpp          menu bar, commands, shortcuts
  SettingsPanel        settings page and settings.xml
  PatternGrid          step grid and page buttons
  PatternBankBar       LED pattern number and Save button
  GroovePanel          groove window
  SamplesPanel, PoolPanel, InstrumentsPanel, ArrangePanel,
  RecordPanel, FirmwarePanel, RemotePanel      one per tab
  Log                  log file and crash handler
  AppFolder.h          where settings and the log are, per system

Without X
  Headless/Session     document, playback and device for the two below
  Headless/Console     what differs between Linux, macOS and Windows consoles
  Terminal/Screen      drawing, menus and dialogs on ncurses (Windows: PDCurses)
  Terminal/Tui         the terminal version
  Terminal/TuiEmulator the emulated Digitakt's front as text
  Web/HttpServer       a small web server and its access rules
  Web/Api              what the page can ask for and do
  Web/page.html        the page, compiled into the program

Tools
  dtk-send             sender without a window, to isolate transfer problems
  dtk-hostcheck        loads one plugin and nothing else, to isolate crashes
  dtk-bench            how much of this machine the engine takes
  build-docs.sh        makes the manual and cheat sheet PDFs
  debug-plugin.sh      runs a plugin under gdb and reports the fault

docs
  MANUAL, CHEATSHEET   as Markdown and PDF
  images               the screenshots
  style                how the PDFs look
```

| Test | Checks | Covers |
|---|---|---|
| TestCore | 55 | format, round trip, sample locks, requests, versions 9 and 10 |
| TestLongPattern | 36 | patterns over 64 steps and their files |
| TestPatternJson | 24 | the JSON pattern files |
| TestGroove | 73 | groove maths, sidecar, undo |
| TestGrooveMidi | 71 | MIDI export and micro timing |
| TestArrangement | 93 | shaping, chain, phrase lanes, rendering |
| TestEngine | 94 | step timing, voices, track lengths, clock, notes, sound from outside |
| TestRack | 11 | plugin hosting with stand-in plugins |
| TestPluginWindow | 20 | the window around an instrument: buttons, size, position |
| TestPatternGrid | 14 | choosing a track's sample: keys, menu, undo |
| TestRecorder | 76 | capture, trimming, rate conversion |
| TestRecordController | 48 | stems, sample rates, settings file |
| TestApi | 53 | +Drive protocol against a simulated device |
| TestSampleImport | 15 | downmix, resampling, header |
| TestFirmware | 46 | OS file check |
| TestSync | 43 | following a DAW, notes from it, two Link programs, web access rules |
| TestLiveRecord | 33 | playing notes in: steps, record and overdub, swing, sources |
| TestEmulator | 34 (62) | the emulated Digitakt: processor, +Drive, OS file, MIDI; in brackets with an OS file |
| TestDigiemu | 3 (48) | digiemu.vst3 like in a DAW: rates, tempo, saving; in brackets with an OS file |
| TestPlugin | 15 | loads the finished VST3 like a DAW does |

857 checks in total. `./build.sh all digiemu-vst --tests` runs all 20 suites;
TestSync, TestLiveRecord, TestEmulator, TestPlugin and TestDigiemu come with the versions they
test. The last two lines of the table do much more with the variable
`DIGITAKT_OS` set to Elektron's OS file, and `DIGITAKT_OS2` to another version. The rack tests
use stand-in plugins that report more than stereo and change channel count
mid-session, so the hosting bugs that only show up with a real VST are caught
without one installed. The engine
tests drive the audio callback directly with scratch buffers and capture the
generated MIDI through a stub sink, so both halves are verified without a sound
card or an instrument: four-on-the-floor lands within two samples of each beat
and stays there at odd block sizes, one bar produces exactly 96 MIDI clocks
with under half a millisecond of jitter, and every note that goes out comes
back off - including when a retrig lands on a track that is still holding one.
The plugin rack exposes the MIDI it has queued for each slot, so instrument
routing is verified with no plugin installed: a trig on M3 reaches rack slot 3
and no other, audio-track trigs never leak into the rack, and MIDI trigs with
nothing loaded stay silent instead of crashing. Live input is checked the same
way: channel 9 reaches M1 for notes and CC alike, a channel below the base is
ignored rather than wrapped, and the two audio mutes are independent.

The earlier Python package is a separate download, for scripting and batch work —
its `--map` option for custom MIDI channel routing has no GUI equivalent yet.

## The log

Every run writes to:

```
~/.config/digitakt-editor/digitakt-editor.log                          Linux
~/Library/Application Support/digitakt-editor/digitakt-editor.log      macOS
%APPDATA%\digitakt-editor\digitakt-editor.log                          Windows
```

The settings and the plugin list are in the same folder.

The previous run is kept beside it as `digitakt-editor.previous.log`, so the
restart after a crash does not overwrite the report of the crash.

Every line is flushed as it is written rather than buffered. That costs a
little speed and buys the one thing that matters when diagnosing a crash: the
last line before it actually reaches the disk.

The log records the audio device and its rate and block size, MIDI ports as
they open, plugin loads with their channel counts and latency, editor windows
opening and closing, and any change a plugin reports about itself.

**Crashes are caught and traced.** A fatal signal - SIGFPE, SIGSEGV and the
rest - writes a stack trace into the log under `trace` before the process
dies. The build passes `-rdynamic` and `-fno-omit-frame-pointer` so those
traces name functions instead of printing bare addresses.

A note on SIGFPE in particular: on Linux it means **integer** division by zero.
Floating-point maths produces NaN or infinity, never a signal. So a "floating
point exception" from a plugin is an integer divide, usually by a sample rate,
block size or channel count that arrived as zero.

### When a plugin's own GUI is the problem

If a plugin crashes or misbehaves in its own interface, tick **Generic
parameter editor** before opening it. That shows a plain list of the plugin's
parameters instead of its GUI, so the plugin still works - you just do not run
its interface code. The audio side is unaffected either way.

The host side of editor handling is deliberately hands-off: the window adopts
whatever size the editor asks for, and is only made resizable if the editor
says it is resizable. A fixed-size VST3 view that gets resized anyway is being
told its dimensions are something it never agreed to, and plugins do layout
arithmetic on those numbers. No minimum size is forced; a genuinely degenerate
size is rescued to 400x200 only because zero is a number things get divided by.

### Isolating a plugin crash

`dtk-hostcheck` loads one plugin and opens its editor, and does nothing else -
no sequencer, no sample pool, no MIDI ports, no audio device, no timers
touching the plugin:

```
build/dtk-hostcheck_artefacts/Release/dtk-hostcheck /path/to/Plugin.vst3
build/dtk-hostcheck_artefacts/Release/dtk-hostcheck /path/to/Plugin.vst3 --generic
build/dtk-hostcheck_artefacts/Release/dtk-hostcheck /path/to/Plugin.vst3 --no-editor
```

It writes to the same log. What the outcomes mean:

| result | conclusion |
|---|---|
| crashes here too | nothing to do with this project's code |
| `--no-editor` is stable, the GUI crashes | the fault is in the plugin's interface |
| `--generic` is stable, native is not | the fault is in the plugin's own GUI, not its parameters |
| stable here, crashes in the editor | something this project does *around* the plugin |

A further split: if it also crashes in a host that is not built on JUCE -
Carla and Reaper are easy to try on Linux - the plugin is at fault. If it is
stable there and crashes in both JUCE hosts, the fault is in JUCE's VST3
hosting on Linux, and the JUCE version is worth changing.

### Reading a crash trace

A trace with frames inside a plugin's `.so` and none of this app's own
functions between them and the signal is a fault inside that plugin. The log
names the signal, and `SIGFPE` specifically means an **integer** divide by zero
- floating point maths produces NaN or infinity and never raises a signal.

`addr2line` is worth a try, but only works if the library carries debug info:

```
file /path/to/Plugin.so                       # "stripped" means addr2line will lie
addr2line -e /path/to/Plugin.so -f -C 0x506b8c
```

On a stripped library `addr2line` prints `??:?` for the source line and falls
back to the nearest *exported* symbol, which can be far from the real code.
A plausible-looking standard-library name with `??:?` beside it is not a
result - it is a miss.

When that happens, gdb gives a real answer:

```
Tools/debug-plugin.sh /path/to/Plugin.vst3
```

That runs the plugin under gdb in the minimal host and, on a crash, prints the
faulting instruction, the registers, both backtraces and where the plugin is
mapped. A typical result reads:

```
=== faulting instruction ===
=> 0x5555556a4c93 <...>:   idiv   %ecx
=== registers ===
rax   0x2a   42
rcx   0x0    0
```

`idiv %ecx` with `rcx` at zero is the whole story: an integer divide by zero,
and the divisor is whatever the plugin put in `ecx`.

**Debug the host, not the plugin.** `gdb Plugin.so` followed by `run` asks
Linux to execute a shared library. It fails instantly with a SIGSEGV at a
meaningless address and every register zeroed, which looks like a dramatic
crash and says nothing at all about the plugin. The plugin has to be loaded
*by* a host for its code to run.

`handle SIGFPE nopass` in the script matters too: without it the signal reaches
the app's own crash handler, which logs a trace and then kills the process
before gdb can be asked anything.

### Plugins that change when their preset changes

A preset can alter a plugin's bus layout, latency or expected block size, and
the host has to respond. Every hosted plugin carries a listener that logs the
change and flags the slot; the message thread acts on it.

What it does matters. A channel-count change needs nothing from the plugin -
only a bigger buffer on the host side - so that is all it does. It does **not**
call `releaseResources` and `prepareToPlay`, because a preset changes while the
plugin's editor is open, and tearing a plugin's resources down underneath its
own interface will crash a plugin that did nothing wrong.

A full re-prepare happens only when the sample rate or block size actually
moved, which means the audio device changed - not while someone is clicking
around in a plugin's UI.

The audio thread never does any of this. It only ever declines to render a
slot whose buffer no longer fits.

## Troubleshooting: the Digitakt sits at WAITING DATA

If you start a SysEx receive on the instrument and it just blinks WAITING DATA,
the bytes are not reaching it. In order of likelihood:

**1. `INPUT FROM` does not include USB.** This is the usual cause.
`SETTINGS > MIDI CONFIG > PORT CONFIG > INPUT FROM` must be `MIDI+USB` or
`USB`. The setting is **saved with the project**, and a new project defaults to
MIDI only - so it silently reverts every time you switch projects.

**2. `USB CONFIG` is set to Overbridge.** `SETTINGS > SYSTEM > USB CONFIG` must
be `USB MIDI`. In Overbridge mode the machine is not a class-compliant MIDI
device and Linux will not talk to it.

**3. Isolate the app from the device** with the bundled command-line sender,
which has no GUI, no audio and no sequencer in the way:

```
cd build/dtk-send_artefacts/Release
./dtk-send --list                      # what ports exist
./dtk-send --verify pattern.syx        # is the file even valid?
./dtk-send --port hw:2,0,0 pattern.syx # send it, byte count reported
```

`--verify` parses the file and prints its storage version without sending
anything. If it reports a parse error, the problem is the file, not the cable.
If `dtk-send` reports all bytes accepted and the machine still waits, the bytes
left this computer and the instrument declined them - which points back at 1
and 2.

**4. Storage version.** `--verify` prints it. A dump written for a newer
Digitakt OS than yours will be refused.

The app now asks the instrument which OS it runs as soon as a MIDI port opens,
and makes new patterns in the matching format, so this should take care of
itself. The mapping is by *build* string rather than the OS string, because the
build is a zero-padded number that compares correctly:

| Digitakt OS | build | pattern | project settings |
|---|---|---|---|
| 1.20 | 0037 | 5 | 3 |
| 1.30 | 0053 | 6 | 5 |
| 1.40 | 0070 | 7 | 6 |
| 1.50 - 1.52A | 0084 - 0097 | **9** | 7 |
| 1.53 | 0104 | 10 | 8 |
| 1.54 | 0107 | 10 | 8 |

So **OS 1.52 writes pattern storage version 9**, which is what the app defaults
to anyway. A build newer than this table still works - it falls back to the
newest known versions and says so, rather than refusing outright the way
elk-herd does.

**OS 1.53 and 1.54 write version 10.** It has the layout of 9 with other version numbers
(found with the emulated Digitakt: 56 of its factory patterns are read and rebuilt
byte for byte). 1.53 also takes in a 9. An older OS ignores a 10, so when you send
one to a real Digitakt with an older OS, or one the editor does not know, it goes
over as a 9.

### A note on how the raw port is opened

JUCE's MIDI output holds the Digitakt's hardware port open through the ALSA
*sequencer*. Opening that same port again for raw access without
`SND_RAWMIDI_APPEND` waits for it to be released, which never happens - so a
plain blocking open freezes whatever thread calls it.

The port is therefore opened with `SND_RAWMIDI_APPEND | SND_RAWMIDI_NONBLOCK`
(falling back to non-blocking alone if a driver rejects APPEND), and writes are
switched back to blocking afterwards so a 31 KB dump still arrives whole. The
open also runs on a worker thread rather than the message thread: enumerating
ALSA cards and opening a hardware port has no business on the thread that
draws the UI, whatever the flags say.

### Why this needed fixing in the code, too

A pattern dump is ~31 KB in a single SysEx message. `juce::MidiOutput` on Linux
goes through the ALSA **sequencer**, and its `sendMessageNow` returns `void` -
the ALSA error code is discarded. The app could not tell a failed send from a
successful one, and said "sent" either way.

Bulk transfers now go over ALSA **rawmidi** instead - the same transport
`amidi` uses. It blocks until the driver has taken every byte, then flushes,
and reports exactly how far it got. Real-time traffic (clock, notes) stays on
the sequencer, where timestamps are what matter. The app picks the rawmidi port
automatically and names the transport it used in the status line, so "sent via
raw MIDI hw:2,0,0" now means something.

## Cautions

- **Back up the target pattern before sending.** Receive it first; if
  something goes wrong you can send it straight back.
- Use a scratch slot until you trust the workflow.
- Storage versions track the device OS. If a future update reports an unknown
  version, the offsets have to come from elk-herd upstream — they're generated
  from Elektron's private headers and can't be re-derived.

## Credits

Format knowledge, offset tables and blank pattern data are Mark Lentczner's
work in [elk-herd](https://github.com/mzero/elk-herd), BSD 2-Clause,
© 2017–2025. This port carries the same licence. Not affiliated with Elektron.

The emulated Digitakt is a C++ rewrite of
[digiemu](https://github.com/irpina/digiemu) in the version of
[orwell68](https://github.com/orwell68/digiemumac), which is based on
[digikit](https://github.com/m-dwyer/digikit). How the hardware behaves and how
the +Drive is laid out was found out there. The processor is new: digiemu uses
Unicorn, whose licence (GPLv2 only) does not go together with JUCE's.

### Licences

Source/Digiemu is GPLv3 or later, which digiemu's "GPLv2 or later" allows. The
rest of this project's own code is BSD 2-Clause, see LICENSE.txt. JUCE is AGPLv3
(or commercial) and Ableton Link is GPLv2 or later. Building and using the programs for yourself
asks nothing of you. If you pass built programs on, they fall under the AGPLv3
as a whole, which means offering the source with them. "Ableton" is a trademark
of Ableton AG, which has nothing to do with this project; VST is a trademark of
Steinberg Media Technologies GmbH.
