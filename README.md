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
- **Emulated Digitakt** for when none is connected: it appears among the MIDI
  ports, takes patterns and notes like a real one, and plays through the
  editor. Linux and macOS; you supply Elektron's OS file.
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

Program changes 0-127 select patterns 1-128. The instrument **queues** the
change until the current pattern ends, so send it a bar early.

**No CC parameter map is shipped.** Published CC tables for the Digitakt II do
not necessarily hold for the Digitakt I, and a map that looks authoritative but
is wrong is worse than none. The CC sender is deliberately raw - channel,
number, value - so check your model's manual for the number you want.

---

## Standalone mode

Nothing here needs the instrument. Open or create a pattern, drop audio files
onto the **Sample pool** tab, and press `F5` (**Tools > Play**).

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
with an emulated one. [digiemu](https://github.com/orwell68/digiemumac) runs the
Digitakt's own operating system in a program of its own. The editor starts it,
connects a MIDI cable to it, and plays its sound.

```bash
./build.sh emulator                        # installs it, once
./build.sh emulator Digitakt_OS1.53.syx    # the same, and sets up that OS
```

**The operating system is Elektron's and is not included.** Download it from the
Digitakt's support page on elektron.se. In the window, **Tools > Set Up Emulated
Digitakt...** does the second step as well. digiemu's authors use OS 1.53. Other
versions, 1.52 among them, are untested there, and the setup asks before trying
one.

Then **Emulated Digitakt** is in the list of MIDI outputs, in the window, the
terminal and the browser. Choosing it starts it and connects both directions.
**Tools > Emulated Digitakt** switches it on and off, and closing its window
switches it off too. It is only offered while no real Digitakt is connected. If
you plug one in while the emulated one runs, that one goes on until you choose
the other.

| | |
|---|---|
| Works like on the real one | Send, Receive, Download, remote control, notes and clock both ways |
| Sound | joins the editor's master, so it can be recorded to a file and sampled |
| Speed of the cable | that of a MIDI cable, not USB: a pattern takes about ten seconds |
| Samples | the factory samples are missing. **LOAD SAMPLES** in its window adds WAV files |
| +Drive samples tab | made for USB, so it may get no answer here |
| Sampling into it, Overbridge, OS update | not there |
| Needs | Python 3.12, a desktop computer's processor (a Raspberry Pi is too slow) and Linux or macOS |
| In the VSTi | not offered |

Where there is no display, it runs without its window and is played over MIDI
only. It keeps its projects between sessions. Everything it has is in
`~/.config/digitakt-editor/emulator` (macOS: `~/Library/Application
Support/digitakt-editor/emulator`); delete that folder to remove it. Its log is
`data/bridge.log` in there.

**What was tested:** the whole path from the editor to the processor's MIDI port
and back, with digiemu's own processor, timers and window, but with a small test
program in place of Elektron's OS, which was not available here. Whether the real
OS takes a pattern over this port has not been tried.

digiemu has no MIDI. `Tools/emulator/midi_port.py` adds the Digitakt's serial
MIDI port to it from the outside; `bridge.py` beside it is the connection to the
editor. digiemu itself is not changed. If notes or dumps get lost, or to try a
faster cable, set `DIGITAKT_MIDI_SPEED` (1 is a MIDI cable) before starting the
editor.

---

## The sample sequencer

The Digitakt gives each audio track one sample from its kit, but any step can
override which sample slot fires. That override is a **parameter lock**, stored
in one of the pattern's 80 p-lock lanes: claim a lane by setting its parameter
id to the sound version's sample parameter and its track to the audio track,
then write a slot number per step.

That is what "sample sequencer" means on this machine, and it is what the grid
now edits. Press `s` / `S` on a step to set its sample slot, `d` to clear it.
Locked steps show the slot number on a green strip:

```
  T3   3  ▪17 ▪42 ▪ 8 ▪55 ▪21 ▪ 9 ▪64      <- eight hats, eight different samples
```

Lanes are managed automatically: locking a step claims a lane, and clearing the
last lock in a lane hands it back, so the 80-lane budget is not eaten by empty
lanes. elk-herd decodes these lanes but never writes them; this does both.

### Shaping a slot

Select a loaded slot in the **Sample pool** tab and the strip under the list
shapes it: attack, decay, sustain, release, pitch in semitones (-24 to +24,
varispeed - so +12 is twice the speed and half the length, as a sampler does),
and reverse.

The raw buffer is never touched. Every change re-derives the playback buffer
from the original, so dragging a knob back and forth does not compound, and
**Reset** costs a pointer swap. Order is fixed at raw -> reverse -> pitch ->
envelope: reversing a resampled buffer would be the same audio at a different
length, and the trim would then land somewhere else.

This is a pool slot, not a track, so every track playing that slot hears it -
which is how the instrument itself behaves.

---

## Arrangement

The **Arrange** tab answers one question in two ways: what plays, and when.

### Pattern chain

A list of the patterns in the opened `.syx` or downloaded project, up to 32
entries. To repeat a pattern, add it more than once: the chain can count repeats
internally, but there is no control for it yet. Switch it on and the editor hands the engine the next pattern **at
the loop point**, never mid-bar; if "send a program change when the slot
changes" is on, the instrument follows.

Changing the Slot field by hand takes the chain off automatic rather than
fighting it - the chain's position follows what you picked, so switching it
back on resumes from there.

A whole project download gives the chain something real to step through:
these are the project's own slots, not invented banks.

### Phrase lanes

Four lanes, each holding one pool slot, a loop length in bars, a volume and
mute/solo, with a grid of cells at 1/4, 1/8 or 1/16. A click toggles a cell; a
right-click cycles its ratchet count.

Two details are worth knowing because they are easy to get wrong:

- **Ratchets replay the slice start.** Four ratchets in a cell are four hits of
  the same opening, a stutter - not the same slice read four times faster.
- **Truncation.** In `free` mode a hit runs to its natural end and lanes
  overlap. In `exclusive` mode a hit is cut to the gap before the next one, so
  a 48000-frame loop at 120 BPM sliced to a quarter-beat plays 3000 frames,
  because the slice is shorter than the 6000-frame gap. Nothing is
  time-stretched - and nothing should be.

### Rendering to WAV

**Export WAV** renders the pattern offline through the same maths the live
engine uses: the same `Groove::delayFor`, the same probability rolls, the same
sample reader. A swung step lands on sample 9000 in a render and on sample 9000
live, which is the test that keeps the two honest.

Two modes:

- **Tail** - plays the chosen number of repetitions and lets the last hits ring
  out, capped so a two-minute pad cannot produce a two-minute tail.
- **Loop** - the body is exactly the pattern's length and anything hanging past
  the end is folded back to the start, so the file loops seamlessly. A sample
  longer than the whole pattern folds round repeatedly and the output still
  ends where it should.

Probability is rolled once per repetition from a seed, so a given seed renders
the same take twice and the report tells you how many trigs the dice took.

**Nothing clips silently.** Four tracks landing on the same step can push the
mix well past full scale, and a WAV writer's response to that is to clamp -
damage you only hear after the file is on the instrument. The renderer measures
the finished take and, if it is over, scales the whole thing down by one gain,
leaving every balance inside it intact. When it does, it says so:

```
Wrote render2.wav - 5.60 s, 4 trig(s) - mix peaked at 3.03, scaled down 9.7 dB to fit
```

A render that already fits is left at exactly the level it was.

---

## Patterns 01-99

The two yellow-green digits above the grid choose a pattern. Click the upper half of a
digit to count up, the lower half to count down, or use the mouse wheel. The
left digit moves in tens. Bright digits have a saved file, dim ones do not.

**Save 01** (it always shows the number) writes the pattern to
`Documents/Digitakt Patterns/pattern-01.json`. A star means unsaved changes.

- Switching numbers never loses work: each pattern is kept in memory, edits and
  all, until you quit. Quitting lists any that are not saved.
- While playing, the newly chosen pattern starts when the current one ends.
- Open, Receive and Download load into the number that is showing.
- **File > Save** is still the `.syx` for the instrument.

### The file

One line per step, holding the values that sound:

```
{ "step": 5, "trig": true, "note": 67, "velocity": 90, "length": 14,
  "probability": 75.0, "sample": 17, "sampleName": "snare",
  "soundPool": null, "locks": ["note", "velocity", "sample"] }
```

MIDI tracks have `instrument` instead of the sample. `locks` lists values set
on the step rather than taken from the track. To edit by hand just change the
value; it becomes a lock because it differs from the track's.

Around the steps are name, tempo, length and swing, and per track the sample or
instrument, defaults, swing, shift and cut group. `device` holds the raw
pattern data, so filters, envelopes and everything else nobody has decoded
come back as well.

Samples are stored by name and file path. Loading a pattern brings them back
into empty pool slots and never replaces a loaded one. Instruments are stored
by name only: if one is missing, the status line says so. The pattern chain and
phrase lanes are not part of the file.

---

## Multirhythms: a length per track

Click a track's name (T1-T8, M1-M8) to select it, then hold **Shift** and
change **Length**. While Shift is down the field turns orange, reads "T3 len"
and edits only that track. To type a number, Shift-click into the field; Shift
can be released while typing.

- The track's length appears in orange beside its name, and an orange line
  marks where it starts over.
- Tracks with their own length are not cut back at the end of the pattern. A
  12-step track against a 16-step pattern drifts and meets it again after three
  passes. The status line says how many passes it takes.
- The pattern's length still decides when a newly chosen pattern comes in, and
  every track then starts from step 1.
- Give a track the pattern's length to make it follow the pattern again.
- WAV and MIDI export play it the same way. Their repetitions start at the
  number that brings all tracks round, up to 16.

Track lengths are saved in the pattern's JSON and in the `.groove` file. They
are **not** in the `.syx`: where the Digitakt keeps them in a dump is not
known. Set them on the instrument with [FUNC] + [PAGE], then [FUNC] + [YES] for
PER TRACK mode, with M.LEN at INF.

---

## Patterns of up to 128 steps

The grid shows two bars at a time. The four orange buttons at the right,
under M8, choose which two, like the PAGE key on the instrument: steps 1-32, 33-64, 65-96 and 97-128.

- Bright orange is the page on screen, dim orange is part of the pattern, and
  an outline means the pattern ends before it. A line marks the page playing.
- The button with an arrow against a bar extends the pattern to the end of
  the page on screen. It only appears when the pattern ends before that. The Length field does the same job.
- The arrow keys turn the page when the selection walks off its edge.

### What this means on a Digitakt I

A Digitakt I pattern holds 64 steps, and its dump has no room for more. So:

- **Playing, WAV and MIDI export, MIDI import and undo** treat the pattern as
  one piece of up to 128 steps.
- **Saving** writes steps 1-64 to the `.syx` as before, and steps 65-128 to
  `<name>.syx.steps` beside it. Keep the two together.
- **Send** takes two goes: steps 1-64 to the slot you choose, then steps
  65-128 to the next slot. Each one overwrites the slot it lands in. Chain the
  two on the instrument to hear the whole pattern: hold [PTN], press and keep
  holding the first pattern's [TRIG] key, then press the second's. If the
  first one switches early, set its change length (CHG) to 64.
- **Auto-send** only uploads steps 1-64.

---

## Updating the instrument's OS

Elektron's own updater does not run on Linux, but the update itself is just a
bulk SysEx write to a device waiting in OS UPGRADE mode - which is why
`amidi -s` is the usual way to do it here. This editor already had the hard
part: a hardened ALSA rawmidi sender, written because JUCE's sequencer path
silently drops large transfers.

So the **Firmware** tab is not really about sending. It is about not sending
the wrong thing.

### What the check refuses

The file is inspected the moment it is chosen, and three mistakes are refused
outright - each of them made by someone who believes they have the right
file:

| What | How it is caught |
| --- | --- |
| A corrupted or truncated download | A SysEx body cannot contain a byte with its high bit set, and the last message must be closed. A file that has been through anything text-shaped fails here. |
| Another instrument's OS | Every message carries its model in the same byte the dump protocol uses. A Digitakt II image on a Digitakt is refused by name. |
| A project backup sent as firmware | Both are large .syx files full of Elektron messages for the same model. Their *message shape* separates them. |

Refusals name the offset or the model rather than just saying no:

```
REFUSED

Byte 5000 is 0x9B, which cannot appear inside a SysEx message. The file is
damaged - download it again and do not let anything edit it on the way.
```

```
REFUSED

This file is for Digitakt II (0x14), but the target is Digitakt (0x0A).
Sending another instrument's OS is how a device is bricked.
```

### What it shows rather than judges

The finer structure of an OS image is not documented by Elektron, so the
check does not pretend to parse it. It reports what it found - size, message
count, message sizes, the model byte - so a user who can see the facts can
catch what the check could not. Anything unusual but not disqualifying (a
file too small for an OS image, very few messages) becomes a warning and
raises a third confirmation rather than a refusal.

### The gate

**Send** stays disabled until all of this is true:

- the file passed,
- a target instrument and a MIDI port are chosen,
- you have confirmed the instrument is in OS UPGRADE mode and *says it is
  waiting*,
- and you have confirmed you will not cut the power.

Then a final dialogue names the file, the instrument and the port, and
defaults to no. Both confirmations are cleared after every run, so the next
send has to be agreed to again rather than inherited.

**Dry run** does everything except write to the port, and needs no promises:
its whole purpose is to be safe to press.

The transfer runs off the message thread - a multi-megabyte blocking write
would otherwise freeze the window for the whole update, which looks exactly
like a crash at the worst possible moment.

### The procedure, on screen

The steps are in the tab rather than in a manual you do not have open,
because the one people miss is the one that matters - the instrument has to
be waiting *before* anything is sent:

```
SETTINGS > SYSTEM > OS UPGRADE
  or hold [FUNC] while switching it on, then press [TRIG 4].
```

When it finishes the instrument restarts by itself. Some updates then upgrade
the bootstrap on that first restart; do not cut the power until it says it is
done.

### What has not been tested

There is no genuine Elektron OS image in this repository and no instrument
attached to the machine this was built on. The message framing and the
position of the model byte are the same ones the dump code here already
relies on, and the fixtures in `Tests/TestFirmware.cpp` are built to them -
but the check has never been run against a real OS file, and no file has ever
been sent to real hardware from this tab. Dry run first, and read what the
report says about your file before you tick anything.

---

## Recording

The **Record** tab does two jobs that are easy to confuse, so they are kept
apart on screen.

### Sampling into a slot

Choose a source, record, and the result lands in a pool slot, playable at
once. It lives in memory only and is gone after quitting. The sources are:

| Source | What it is |
| --- | --- |
| Audio input | Whatever the open device is hearing. With the Digitakt as the audio device that is the Digitakt itself, over USB. |
| Hosted instruments | The eight VST/LV2 instruments summed, without the sample tracks on top. |
| Master | Everything, exactly as it leaves the application. |
| One track | A single track's own bus. |

This is the resampling workflow: play an instrument, or the Digitakt, and
keep the result as a sample you can trig.

The capture is mono, because the destination is: Digitakt samples are mono and
the pool stores mono. A stereo source is **averaged** on the way in, not
summed - summing two correlated channels would add 6 dB and clip a source that
was sitting just under the top.

The buffer is sized once, before recording starts, and the recorder stops when
it reaches the end rather than wrapping over its own beginning. An allocating
recorder is a recorder that drops out, and a wrapping one quietly destroys the
take you were making.

**Trim silence** cuts the dead air at both ends, keeping 5 ms before the first
transient so the attack is not clipped by the trim itself. The threshold is
relative to the take's own peak, so a quiet recording is not mistaken for an
empty one and trimmed away; a take that never crosses the threshold is kept
whole. **Normalise** is offered rather than applied, because a loop meant to
sit under something else should keep its level.

### Recording to files

Tick the master and whichever of the sixteen tracks you want, choose a folder,
and press record: one stereo .wav each (24-bit unless
the settings page says otherwise), written while the sequencer
runs. Files are named for the session - `take_master.wav`, `take_T1.wav`,
`take_M3.wav` - and a track that was not ticked writes no file.

This is different from **Export WAV**, which renders offline and only produces
the mixed master. Stems have to be recorded, because they are what actually
happened, hosted instruments and all.

The audio thread hands each block to a FIFO and a background thread does the
file I/O, so it never waits for a disk. If the disk cannot keep up anyway, the
panel says so rather than leaving you to find the gaps later.

### How the buses work, and why the master is safe

Each track's audio is collected on its own stereo bus **beside** the master,
never instead of it: the master's code path does not change at all when a
recorder is attached. That is worth stating precisely because it is the thing
you would most want to be true and least like to test by ear - so the engine
suite tests it directly, rendering the same pattern with and without a tap and
checking the output is **bit-identical**.

It also means the stems add back up to the master, because they are literally
the same additions counted twice. That is checked twice over: inside the engine
on the buses, and on the written files after a round trip through 24-bit.

An audition is the one exception. It reaches the master and no stem: it is you
listening, not part of the arrangement.

The tap is attached only while something is recording, so an idle editor does
not pay for any of this.

### Audio inputs

The editor asks the audio device for two inputs as well as two outputs, since
without an input there is nothing to sample the Digitakt with. A machine with
no input at all refuses that, so it falls back to outputs only - an editor that
will not make a sound because it could not find a microphone would be worse
than one that cannot sample. The log says which it got, and trying to record
from an input that is not there is refused with an explanation rather than a
recording that stays at 0.0 s.

---

## Getting the groove onto the instrument

The swing, the per-track shift and the probability live in the `.groove`
sidecar because the bytes that would hold them inside a dump have never been
identified. That keeps the dump byte-exact, but it strands the groove on this
computer: it cannot be uploaded and it cannot be saved into a pattern.

**Export MIDI** is the way out. Rather than writing timing the dump format will
not accept, it writes the timing into the notes: every trig becomes a MIDI note
placed at the moment it actually sounds, swing and shift already applied.

The ticks come from the same `Groove::delayFor` the audio renderer and the live
engine use, so a note in the file sits on the instant the render puts the
sample. One piece of arithmetic, three consumers - and a test that fails the
moment they drift apart.

### What comes out

A type-1 MIDI file at 960 ppq by default (a multiple of 96, so every nudge the
Digitakt can express is a whole number of ticks), one chunk per track that has
trigs, each on its own channel:

```
T1  ch 1    tick     0 = step  0.00
            tick   960 = step  4.00
T2  ch 2    tick   360 = step  1.50      <- 75 % swing, half a step late
            tick   840 = step  3.50
```

Options: repetitions, resolution, whether to bake the groove in or write the
straight grid, whether to roll the probability dice once or write every trig,
which tracks, and the note length.

Notes are clipped to just short of the next trig on their own track. Digitakt
audio tracks are monophonic, and when the instrument is live recording an
overlapping note can erase the trig before it - a note that outstays its step
is not expressive here, it is destructive. The report says how many were
shortened.

### Playing it into the Digitakt

With a port open the dialog also offers **Play into the device**, which sends
the same event list out in real time, after one bar of count-in.

On the instrument: make sure live recording is **not** quantised, then hold
REC and double-tap PLAY to arm unquantised live recording. The Digitakt stores
what arrives as micro timing on each trig. Two limits are the device's, not
this program's: one event per step per track, and the trigs still land on the
sixteenth grid with an offset, not between steps.

### The micro-timing reading

The Digitakt nudges a trig in units of 1/384 of a whole note - 1/24 of a
sixteenth step, reaching 23 units, which is everything up to but not including
the next step. So the swings it can store are exactly 50 % + n x 2.0833 %, and
most slider positions fall between two of them.

The export dialog says which one yours lands on, so the groove can also be
dialled in by hand with no computer attached:

```
On the instrument: nudge every off-beat trig by +1/32 (12/384), which is exact.
On the instrument: nudge every off-beat trig by +1/128 (3/384), the nearest it
can store - that is 56.25 % against your 56.50 %.
```

A MIDI tick at 960 ppq and 120 BPM is 0.52 ms, about a tenth of the device's
own 5.2 ms nudge, so nothing is lost on the way in. A shift given in
milliseconds lands on the nearest tick; the tests pin that error at half a tick
and prove it does not accumulate.

---

## Why this is a port, not a wrapper

JUCE is C++ and the previous tool was Python, so wrapping would have meant
shipping a Python runtime and marshalling 27 KB dumps across a process
boundary on every edit. Instead the format layer was ported to C++
(`DigitaktCore.h/.cpp`, ~1,100 lines) and the Python tool is left intact for
scripting.

**The port is verified, not assumed.** `DigitaktCore` has no JUCE dependency,
so it compiles and tests standalone. One of those tests builds a pattern with
a known set of edits and writes it out; the Python implementation builds the
same pattern independently. The two files hash identically:

```
python:  31613 bytes  sha256 94909e823e477dbf25a7bd148eb24e3c
c++   :  31613 bytes  sha256 94909e823e477dbf25a7bd148eb24e3c
```

That matters because a dump is ~27 KB of which this code models about 2%.
Everything else is captured verbatim and written back untouched. All ten
Digitakt storage versions round-trip byte-for-byte, enforced by the tests.

---

## Build

```bash
./build.sh window    # the window ("x11" means the same)
./build.sh tui       # for the terminal
./build.sh web       # for the browser
./build.sh vsti      # the VST3 instrument
./build.sh all       # all four
./build.sh bench     # a test of how much of this machine it needs
./build.sh emulator  # an emulated Digitakt, see above
./build.sh docs      # the manual and the cheat sheet as PDF
```

This is for Linux and macOS. On Windows it is `build window` and so on.

The results land in `dist/`. Several can be named at once, as in
`./build.sh tui web`. The script checks for missing packages first and prints
the `apt` line that installs them.

| Option | Effect |
|---|---|
| `--clean` | Start over instead of building only what changed |
| `--install` | Also copy the VST3 and the programs to where the system looks for them |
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
| **Tools** | Play (`F5`), Loop, Ableton Link (`Ctrl+K`), Download, Receive, Send, Probe, Emulated Digitakt |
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
  SoundSettings        settings.xml, shared by the standalone versions

Digitakt
  DigitaktMidi         device I/O and MIDI file import
  RawMidiOut           ALSA rawmidi bulk output (the reliable path)
  DumpRequester        requests patterns and whole projects
  ElektronApi          +Drive protocol: folders, file transfer (no JUCE)
  ApiClient            requests, timeouts, upload queue
  SampleImport         audio file to mono 48 kHz to +Drive format
  MidiOut.h            a MIDI port, or the emulated Digitakt in its place
  EmulatorLink         the emulated Digitakt: starting it, MIDI, sound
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
  Web/HttpServer       a small web server and its access rules
  Web/Api              what the page can ask for and do
  Web/page.html        the page, compiled into the program

Tools
  dtk-send             sender without a window, to isolate transfer problems
  dtk-hostcheck        loads one plugin and nothing else, to isolate crashes
  dtk-bench            how much of this machine the engine takes
  build-docs.sh        makes the manual and cheat sheet PDFs
  emulator/            install.sh, bridge.py, midi_port.py and their tests
  debug-plugin.sh      runs a plugin under gdb and reports the fault

docs
  MANUAL, CHEATSHEET   as Markdown and PDF
  images               the screenshots
  style                how the PDFs look
```

| Test | Checks | Covers |
|---|---|---|
| TestCore | 46 | format, round trip, sample locks, requests |
| TestLongPattern | 36 | patterns over 64 steps and their files |
| TestPatternJson | 24 | the JSON pattern files |
| TestGroove | 55 | groove maths, sidecar, undo |
| TestGrooveMidi | 71 | MIDI export and micro timing |
| TestArrangement | 93 | shaping, chain, phrase lanes, rendering |
| TestEngine | 88 | step timing, voices, track lengths, clock, notes, sound from outside |
| TestRack | 11 | plugin hosting with stand-in plugins |
| TestPluginWindow | 20 | the window around an instrument: buttons, size, position |
| TestPatternGrid | 14 | choosing a track's sample: keys, menu, undo |
| TestRecorder | 76 | capture, trimming, rate conversion |
| TestRecordController | 48 | stems, sample rates, settings file |
| TestApi | 53 | +Drive protocol against a simulated device |
| TestSampleImport | 15 | downmix, resampling, header |
| TestFirmware | 46 | OS file check |
| TestSync | 43 | following a DAW, notes from it, two Link programs, web access rules |
| TestEmulator | 35 | MIDI, sound, start and end of the emulated Digitakt, when it is listed |
| TestPlugin | 15 | loads the finished VST3 like a DAW does |

789 checks in total. `./build.sh all --tests` runs all 18 suites; TestSync,
TestEmulator and TestPlugin come with the versions they test. The rack tests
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

The emulator's side has tests of its own in Tools/emulator (`test_midi_port.py`,
`test_bridge.py`), which run real ColdFire code on digiemu's processor.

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

So **OS 1.52 writes pattern storage version 9**, which is what the app defaults
to anyway. A build newer than this table still works - it falls back to the
newest known versions and says so, rather than refusing outright the way
elk-herd does.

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

The emulated Digitakt is [digiemu](https://github.com/irpina/digiemu) in the
version of [orwell68](https://github.com/orwell68/digiemumac), GPLv2 or later,
based on [digikit](https://github.com/m-dwyer/digikit). It is downloaded by
`./build.sh emulator` and runs as a program of its own. The files in
Tools/emulator carry its licence.

The other parts have licences of their own: JUCE is AGPLv3 (or commercial) and
Ableton Link is GPLv2 or later. Building and using the programs for yourself
asks nothing of you. If you pass built programs on, they fall under the AGPLv3
as a whole, which means offering the source with them. "Ableton" is a trademark
of Ableton AG, which has nothing to do with this project; VST is a trademark of
Steinberg Media Technologies GmbH.
