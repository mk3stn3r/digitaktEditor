# Digitakt Pattern Editor – Manual

This manual explains what each part of the editor does and how to use it. For
the keys alone, see the [cheat sheet](CHEATSHEET.md). It describes the window version; chapters 17
to 19 cover what is different in the terminal, in a browser and in a DAW. For
building, file formats and technical background, see the [README](../README.md).

Contents

1. [First steps](#1-first-steps)
2. [The window](#2-the-window)
3. [Entering a pattern](#3-entering-a-pattern)
4. [Long patterns and track lengths](#4-long-patterns-and-track-lengths)
5. [Patterns 01–99 and saving](#5-patterns-0199-and-saving)
6. [Samples](#6-samples)
7. [Groove, chance and cut groups](#7-groove-chance-and-cut-groups)
8. [Instruments on the MIDI tracks](#8-instruments-on-the-midi-tracks)
9. [Pattern chain and phrase lanes](#9-pattern-chain-and-phrase-lanes)
10. [Recording](#10-recording)
11. [Exporting WAV and MIDI](#11-exporting-wav-and-midi)
12. [Working with the Digitakt](#12-working-with-the-digitakt)
13. [Remote control](#13-remote-control)
14. [Updating the Digitakt's OS](#14-updating-the-digitakts-os)
15. [Settings](#15-settings)
16. [Ableton Link](#16-ableton-link)
17. [In the terminal](#17-in-the-terminal)
18. [In the browser](#18-in-the-browser)
19. [In a DAW](#19-in-a-daw)
20. [What is saved, and what is not](#20-what-is-saved-and-what-is-not)
21. [When something does not work](#21-when-something-does-not-work)
22. [What hardware it needs](#22-what-hardware-it-needs)

## 1. First steps

You do not need a Digitakt for this. The editor plays through your computer.

1. Open the **Sample pool** tab and drop a few audio files onto the list, for
   example a kick on slot 1 and a snare on slot 2.
2. Go back to the **Pattern** tab and click steps in the grid to switch them on.
3. The small number beside each track name is the slot that track plays. In a
   new pattern this is slot 1 on every track. Click the number and choose
   another sample.
4. Press **Play** (▶) above the grid, or `F5`, and **Stop** (■) or `F5` again to
   end. You can go on editing while it plays.
5. Click **Save 01**.

If you hear nothing, open **File > Settings...** and check the output device.

## 2. The window

This manual was written on Linux. On macOS, read Command wherever it says `Ctrl`,
except in the terminal version.

![The main window with numbered parts](images/overview.png)

| | Part | What it is for |
|---|---|---|
| 1 | Menus | Every command, with its shortcut beside it |
| 2 | Name, Tempo, Length, Slot | The pattern's basics. **Slot** is its place on the Digitakt |
| 3 | Digitakt port | MIDI output and input. A connected Digitakt is picked automatically |
| 4 | Tabs | `Ctrl+1` to `Ctrl+8` |
| 5 | Pattern number | Which of the 99 patterns you are working on, and its Save button |
| 6 | Play, Stop, Record, Overdub | See [Playing notes in](#playing-notes-in) for the last two |
| 7 | Track names | Click one to select the track without changing a step |
| 8 | Step grid | Eight sample tracks (T1–T8) and eight MIDI tracks (M1–M8) |
| 9 | Page buttons | Which 32 steps are shown |
| 10 | Step line | All values of the selected step |
| 11 | Status line | What just happened. Problems appear in red |

![The File and Tools menus](images/menus.png)

In the menus, Play, Download, Receive and "Play into the device" have no separate
entry for stopping. While one runs, its menu entry becomes the one that stops it. A star in
the window title means there are changes that are not in the `.syx` file.

## 3. Entering a pattern

**With the mouse:** click a step to switch it on or off. Hold the button and
drag to paint or erase several.

**With the keyboard:** move with the arrow keys and press `Space` to switch the
step on or off. These keys change the selected step. The small letter goes
down, the capital (with Shift) goes up:

| Keys | Changes |
|---|---|
| `n` `N` | Note. On a sample track 60 is the original pitch |
| `v` `V` | Velocity |
| `l` `L` | Length of the note |
| `p` `P` | Chance, in steps of 5 % |
| `s` `S` | Which sample slot this step plays |
| `t` `T` | Which sample slot the whole track plays |
| `d` | Back to the track's own sample |
| `c` | Clears the step's own note, velocity, length and sample |
| `C` | Clears the whole track |

A value set on a step is called a **lock**. A step without locks uses the
track's values, shown in the step line as "track default".

**A track's own sample** is the small number beside its name. Click it for a list
of the samples in the pool, or press `t` and `T` for the slot before and after.
**All slots** in that list also has the empty ones, for samples that are only on
the Digitakt. Steps with a sample of their own keep it.

![Choosing the sample of a track](images/track-sample.png)

How to read a step:

- **Blue** is a normal trig, **amber** has its own note.
- The **height** of the fill is the velocity.
- A **green strip** with a number is the step's own sample slot.
- **White dots** mean the step does not always play: three dots is likely, one
  is rare.

Every change can be undone with `Ctrl+Z` and brought back with `Ctrl+Y`, up to
100 steps back. A drag counts as one change.

### Playing notes in

The red buttons above the grid record what you play, into the steps:

| Button | Key | What it does |
|---|---|---|
| **Record** (filled circle) | `R` | A track you play starts over empty. Tracks you do not play stay as they are |
| **Overdub** (circle with a plus) | `O` | What you play is added to what is there |

Both start the pattern if it is not playing. Press the button again, or **Play**, to
end the recording while the pattern goes on, or **Stop** to end both. Each round of
the pattern adds to the one before. One `Ctrl+Z` takes back the whole take.

You can play with:

- **Your keyboard**: `1` to `8` are T1 to T8. They also sound while nothing is
  recorded.
- **A MIDI keyboard**: choose it as input at the top. It plays the selected
  track, M1–M8 included, with its pitch and velocity.
- **The Digitakt's keys**: on the Digitakt, set `SETTINGS > MIDI CONFIG > PORT
  CONFIG > TRIG KEY DST` to INT+EXT once. To get the pitch in keyboard mode as
  well, set OUTPUT CH there to TRK CH.

Every note goes to the nearest step. A track's swing and the delay of your sound
card are allowed for. Each step holds one note, so of a chord the last one stays. Notes on
M1–M8 also get their length; samples on T1–T8 ring out.

While a chain plays (**Arrange** tab), you cannot record. There is no metronome:
for an empty pattern, put a few steps in first as a guide. The **Record** tab is
something else: it records sound.

To bring in a part from a DAW, use **File > Import MIDI...**. MIDI channel 1
goes to T1, channel 2 to T2 and so on. The status line reports notes that did
not fit.

## 4. Long patterns and track lengths

### Up to 128 steps

Set **Length** to anything up to 128. The grid shows two bars at a time and the
buttons under M8 switch between them:

![The page buttons](images/pages.png)

- **Bright orange** is the page you see, **dim orange** is part of the pattern,
  an **outline** is beyond its end.
- The **arrow button** appears on a page beyond the end. It extends the pattern
  up to that page.
- While playing, a line under a button marks the page being played.
- `Alt+1` to `Alt+4` switch pages too, and the arrow keys turn the page at the
  edge.

A Digitakt I pattern has at most 64 steps. The editor sends a longer one as two
patterns; see [Sending](#sending-a-pattern).

### A different length for one track

This makes multirhythms: a hi-hat of 12 steps over a kick of 16, for example.

1. Click the track's name.
2. Hold **Shift**. The Length field turns orange and shows the track, such as
   "T3 len".
3. Change the length with the buttons, or click into the field and type. You
   can let go of Shift while typing.

![Track T3 has its own length of 12](images/track-length.png)

The length appears in orange beside the track, and an orange line marks where
it starts over. Give the track the pattern's length again to undo this.

**Edit > Restart All Tracks** makes all tracks start over together every 16 to
256 steps. The Digitakt calls this M.LEN.

Track lengths are part of the pattern when you send, receive or download it, or
save it as `.syx`. On the Digitakt you find them with [FUNC] + [PAGE]. Only
patterns of more than 64 steps go over without them.

If a pattern's SCALE on the Digitakt is not 1x, the status line says so: the
editor always plays at 1x.

## 5. Patterns 01–99 and saving

![The pattern number and Save button](images/selector.png)

Click the **upper half** of a digit to count up and the **lower half** to count
down. The left digit moves in tens. The mouse wheel moves one by one. Bright
digits have a saved file, dim ones do not.

**Save 01** (`Ctrl+B`) writes the pattern as a readable JSON file to
`Documents/Digitakt Patterns/pattern-01.json`.

- You can switch numbers without saving. Unsaved patterns are kept until you
  quit, and quitting tells you which ones they are.
- While playing, the new pattern starts when the current one has finished.

There are two ways to save:

| | Command | Use it for |
|---|---|---|
| Pattern file | **Save 01**, `Ctrl+B` | Your own work. Holds everything about the pattern, including groove and chance |
| Digitakt file | **File > Save**, `Ctrl+S` | A `.syx` as the Digitakt sends and receives it |

What a `.syx` cannot hold goes into small files beside it: `.syx.groove` for
groove, chance and track lengths, and `.syx.steps` for steps 65–128. Keep them
together.

## 6. Samples

There are two places for samples, with a tab each:

- **Sample pool**: 127 slots on your computer. This is what the editor plays.
- **+Drive samples**: the storage inside the connected Digitakt.

### Sample pool

![The sample pool with a slot selected](images/sample-pool.png)

- Drop a file onto a slot to load it. Drop several and they fill the free slots
  from there. WAV, AIFF, FLAC, Ogg and MP3 all work.
- Double-click a slot to hear it.
- Slots with a green number are used by the current pattern.

The knobs below shape the selected slot: attack, decay, sustain, release, pitch
(±24 semitones, which also changes the length) and reverse. The original stays
untouched, and **Reset** brings it back. Shaping applies wherever the slot is
played.

### +Drive samples

![The buttons of the +Drive tab](images/drive.png)

Connect the Digitakt and press **Refresh**.

- **Upload**: drop files onto the list. They are converted to mono, 48 kHz, and
  you see a summary before anything is sent.
- **Download**: select samples and press **Download** to save them as WAV files.
  Existing files are never overwritten.
- **Assign**: double-click a sample to put it into one of the project's slots.
  For this the project must be loaded first with **Tools > Download > Whole
  project**.

Transfers run at MIDI speed, so long samples take a while.

## 7. Groove, chance and cut groups

Open **Edit > Groove...** (`Ctrl+G`).

![The groove window](images/groove.png)

- **Pattern swing** delays every second step. 50 % is straight, 75 % the most.
- **Swing (own)**: tick a track to give it its own swing.
- **Shift** moves a whole track late, by up to 60 ms.
- **Cut group** decides which sounds stop each other:
  - **Own**: a new hit stops the track's previous one. This is the default.
  - **Off**: hits ring over each other.
  - **Group 1–4**: any hit in the group stops the others. Put the closed and
    the open hi-hat in the same group.

**Chance** is set per step. Right-click a step, or use `p` and `P`:

![The chance menu on a step](images/chance.png)

Groove, chance and cut groups are heard in the editor, but they are **not sent**
with the pattern. To get swing and shift onto the Digitakt, see
[Exporting MIDI](#midi).

## 8. Instruments on the MIDI tracks

The Digitakt's MIDI tracks make no sound of their own. Here each one can play a
VST3 or LV2 instrument on your computer.

![The Instruments tab](images/instruments.png)

1. Press **Scan for plugins...**. This is only needed once.
2. Select a track, press **Assign to track...** and choose an instrument.
3. Enter notes on M1–M8 like on any other track.
4. Double-click a track to open the plugin's window. If that window causes
   trouble, tick **Generic parameter editor** for a plain one.

**Putting the window away again.** The instrument keeps playing in every case:

- **×** in its title bar closes it, and **–** minimises it to the taskbar.
- On the page, select the track and press **Close window**. The same button says
  **Open window** or **Show window** when it is closed or minimised, and the list
  shows which windows are open.
- **Window > Hide Instrument Windows** (`Ctrl+H`) puts all of them away at once
  and brings the same ones back, each where it was. On macOS it is
  `Shift+Cmd+H`.

**Playing them from the Digitakt:** tick **Play these from the Digitakt's MIDI
tracks** and set **M1 channel** to the channel M1 sends on. M2 to M8 follow on
the next channels.

**Sampling an instrument into the Digitakt**, over USB (Digitakt OS 1.20 or
later):

1. On the Digitakt: `SETTINGS > SYSTEM > USB CONFIG` = USB AUDIO/MIDI.
2. In **File > Settings...** choose the Digitakt as output.
3. Turn off **Sample tracks to the output**.
4. On the Digitakt: `SAMPLING`, `SOURCE` = MAIN L+R, then record.

## 9. Pattern chain and phrase lanes

![The Arrange tab](images/arrange.png)

### Pattern chain

A list of patterns that play one after the other. Press **Add...** for each
pattern and tick **Play the chain**. To repeat a pattern, add it again. The
list holds up to 32 entries, and changes always happen at the end of a pattern.

The chain uses the patterns of the opened `.syx` file or downloaded project. It
does not use the numbers 01–99. Download a whole project to have more than one.

### Phrase lanes

Four extra lanes that play slices of a loop from the sample pool over the
pattern.

1. Choose a loop, the grid (1/4, 1/8 or 1/16) and the loop's length in bars.
2. Click a cell to play that part of the loop.
3. Right-click a cell to repeat it quickly (a ratchet). Each further
   right-click adds a repeat, up to four, then it starts again at one.

**M** mutes a lane, **S** plays only that lane. **Overlap** decides what happens
when slices meet: *Free* lets them ring, *Exclusive* cuts each one off at the
next. Loops are not stretched, so use ones that match the tempo.

## 10. Recording

![The Record tab](images/record.png)

### Sample into a slot

1. Choose a **source**: the audio input, the instruments, the master or a
   single track.
2. Set the longest time (up to 120 s) and press **Record**. Press it again to
   stop.
3. Choose **Trim silence** and **Normalise** as you like.
4. **Keep in slot** puts the take into the sample pool. **Discard** throws it
   away.

A take in the pool exists only in memory and is **lost when you quit**. To keep
it, record to files as well, or use it in an exported WAV.

To sample the Digitakt itself, choose it as input device in the settings.

### Record to files

Tick **Master** and the tracks you want, choose a folder, press **Record stems**
and start playback. You get one stereo WAV per ticked track, named after the
session: `take_master.wav`, `take_T1.wav` and so on.

## 11. Exporting WAV and MIDI

### WAV

**File > Export WAV...** (`Ctrl+Shift+E`) renders the pattern to a file, faster
than playing it. It contains the sample tracks and phrase lanes. For the plugin
instruments, record stems instead.

![The WAV export dialog](images/export-wav.png)

- **Tail** lets the last sounds ring out.
- **Loop** makes a file that loops without a gap.

If the mix would be too loud for the file, it is turned down as a whole and the
status line says by how much. Sample rate and bit depth are in the settings.

### MIDI

**File > Export MIDI...** (`Ctrl+E`) writes every trig as a note at the moment
it really sounds, swing and shift included.

![The MIDI export dialog](images/export-midi.png)

With a Digitakt connected there is also **Play into the device**. This records
the groove into the Digitakt as micro timing:

1. On the Digitakt, make sure live recording is **not** quantised.
2. Hold [REC] and press [PLAY] twice.
3. Press **Play into the device**. One bar of count-in comes first.

The dialog also names the nudge that matches your swing, in case you prefer to
set it by hand.

## 12. Working with the Digitakt

Connect it by USB and set on the Digitakt, once:

- `SETTINGS > SYSTEM > USB CONFIG` = USB MIDI (or USB AUDIO/MIDI)
- `SETTINGS > MIDI CONFIG > PORT CONFIG`: `INPUT FROM` = MIDI+USB, and
  `OUTPUT TO` including USB

`INPUT FROM` belongs to the project. A new project starts with MIDI only, which
is the usual reason for a Digitakt that waits for data and gets none.

### Getting patterns

**Tools > Download from Digitakt...** (`Ctrl+D`) fetches one pattern or the
whole project. There is nothing to press on the Digitakt. A whole project takes
about a minute or more.

If that gets no answer, use **Tools > Receive from Digitakt** (`Ctrl+R`), start
`SETTINGS > SYSEX DUMP > SYSEX SEND` on the Digitakt, then choose **Tools > Stop
Receiving and Load**.

### Sending a pattern

Sending **overwrites** the pattern in the slot you choose. Back it up first.

1. On the Digitakt: `SETTINGS > SYSEX DUMP > SYSEX RECEIVE > PATTERN`, choose
   the slot, and wait for WAITING DATA.
2. In the editor: **Tools > Send to Digitakt...** (`Ctrl+U`).

A pattern longer than 64 steps goes over in two parts, into two slots next to
each other. To chain them on the Digitakt, hold [PTN], press and keep holding
the first pattern's [TRIG] key, then press the second's.

What a sent pattern does **not** contain: swing, shift, chance and cut
groups. Track lengths go along in patterns of up to 64 steps.

### Comparing

**Tools > Probe** compares the current pattern with a `.syx` file and lists
every difference. It is mainly a tool for finding out how the format works.

### Without one: the emulated Digitakt

When no Digitakt is connected, you can work standalone or with an emulated one.
It is part of the editor and runs the Digitakt's own operating system. You
supply that: a `.syx` file from the Digitakt's page on elektron.se. Versions 1.53
and 1.54 were tried.

Put the file into a folder of your choice and name that folder under **File >
Settings... > Emulator**. If there are several versions in it, pick one from the
list. Then choose **Tools > Emulated Digitakt**. (Without a folder, it asks for
the file the first time.) Its front opens with the display and all keys, and its
sound comes out of the editor. Close it to go back to working standalone. Your projects stay.

| On its front | |
|---|---|
| Turn a knob | Drag it up or down, or scroll |
| Press a knob | Click it |
| Hold a key, as in FUNC + PLAY | Hold `F` on your keyboard and click PLAY. Or shift-click FUNC, click PLAY, and let go with `Esc` |
| Lock a parameter on step 4 | Hold `4`, then drag a knob |

Your keyboard works as soon as its window is in front. The letters are on the
keys of the front:

| Key | On the Digitakt |
|---|---|
| `F` `P` `B` `T` | FUNC, PTN, BANK, TRK |
| `M` `R` `S` `Space` | TEMPO, REC, STOP, PLAY |
| `1`–`8` | Steps 1–8 |
| `Ctrl+1`–`Ctrl+8` | Steps 9–16 (macOS: `Cmd`, browser: `Shift`) |
| `Enter` `Backspace` | YES, NO |
| Arrow keys | Arrow keys |

**Tools > Send to Digitakt...** brings the pattern **with its samples**. Nothing has to be set
on the Digitakt for it. The samples go into the slots they have in your sample
pool. What was in that pattern and in
those slots is replaced. Save the project on
the Digitakt afterwards to keep it.

It is in step with the editor at once: it takes its tempo, starts and stops with
it, and plays the trigs of all tracks. If the editor is playing already, the
Digitakt comes in when the pattern begins again. The **Remote** tab shows what is
sent, and you can untick parts of it:

- **Send trigs as notes**: untick it after you have sent the pattern, or each hit
  is played twice.
- **Also play the local sample pool**: untick it to hear only the Digitakt.

To make it change patterns with the Slot field, turn on PROG CH RECEIVE on it
once, under `SETTINGS > MIDI CONFIG > SYNC`. PLAY on its own front starts only
the Digitakt, not the editor.

Receive and download are used as described here. What else differs:

- `USB CONFIG` does not matter, and `INPUT FROM` can stay at MIDI.
- The factory samples are missing, so the factory patterns are silent. Add your
  own by sending a pattern, or with **LOAD SAMPLES**, or drop them on the front.
  Loaded ones are in the folder `incoming`; assign them under SETTINGS > SAMPLES.
- The **+Drive samples** tab gets no answer.

**CHANGE OS** or the list in the settings takes another version. Projects and samples stay, but save your
project on the Digitakt first: it starts again from its +Drive.

It is offered only while no real Digitakt is connected. Patterns from there can
be sent to a real Digitakt with OS 1.50 or later: the editor converts them.

**In the terminal** the keys are written under the display: `1`-`8` and `q`-`i`
are the steps, the row `a s d f g h j k` turns knobs A to H up (with Shift: down), and `x` is FUNC for
the key after it. `Esc` goes back to the pattern.

**In the browser** it opens over the page. The keyboard holds keys there too, with `Shift+1`–`Shift+8` for steps 9–16.

### The emulated Digitakt alone: digiemu

`./build.sh digiemu-standalone` makes a program of it, `./build.sh digiemu-vst`
a VST3 instrument for your DAW.

- In a DAW it follows tempo, start and stop, and begins with the next bar. The
  parameter **Follow the DAW** switches that off.
- The DAW's project saves everything in it, samples included. Two instances are
  two Digitakts.
- Notes on channels 1-8 play its tracks.
- The program mutes its audio input at first, against feedback. To sample with
  it, press **Settings...** in the yellow bar and untick **Mute audio input**.
- The program shares its Digitakt with the editor. Only one of the two can have
  it on at a time.

## 13. Remote control

The Digitakt can play along live while you edit, without sending any pattern.
The editor becomes the clock and triggers the Digitakt's own samples.

![The Remote tab](images/remote.png)

On the Digitakt, turn on CLOCK RECEIVE and TRANSPORT RECEIVE under `SETTINGS >
MIDI CONFIG > SYNC`, and set tracks 1–8 to consecutive channels under `MIDI
CONFIG > CHANNELS`. Then:

- **Drive the Digitakt from this transport**: play and stop, clock and trigs go
  to the Digitakt. Nothing on it is changed.
- **Send a program change when the slot changes**: the Digitakt switches
  pattern along with the Slot field. Turn on PROG CH RECEIVE on it, and leave
  PROGRAM CH IN at the auto channel, 14.
- **Auto-send the edited pattern to its slot**: every edit is uploaded and
  **overwrites that slot** without asking again. Use a spare slot. Only steps
  1–64 are sent.
- **CC**: sends a single controller value.

## 14. Updating the Digitakt's OS

**Read this first.** A wrong or damaged file, or losing power halfway, can leave
the Digitakt unable to start. This tab has **never been tested with a real OS
file or a real Digitakt**. Back up your projects before using it.

![The Firmware tab](images/firmware.png)

1. Press **Choose OS file...** and pick the `.syx` from Elektron. The editor
   refuses damaged files, files for another model and project backups.
2. Read the report, then press **Dry run**. It goes through everything without
   sending.
3. On the Digitakt: `SETTINGS > SYSTEM > OS UPGRADE`, or hold [FUNC] while
   switching it on and press [TRIG 4]. Wait until it says it is waiting.
4. Tick both confirmations and press **Send OS to instrument**.
5. Do not switch it off until it has restarted and says it is done.

## 15. Settings

**File > Settings...** (`Ctrl+,`) stays open while you work. It has two tabs,
**Sound** and **Emulator**. Emulator is where the emulated Digitakt's OS file
comes from, see chapter 12. Sound has:

![The settings page](images/settings.png)

- **Audio device**: output, input, channels, sample rate and buffer size, with a
  test tone. A smaller buffer reacts faster, a larger one avoids dropouts.
- **Look for new devices**: press it if you plugged something in after starting
  the editor.
- **Levels**: master volume, and the sample tracks and instruments on or off.
- **WAV files**: sample rate for exports, bit depth for exports and stems.
- **Restore defaults** resets the whole page.

48000 Hz is the best choice, because the Digitakt works at that rate.

## 16. Ableton Link

Link keeps the tempo and the beat of several programs together, on one computer
or over the network: Ableton Live, other music programs, apps on a tablet.

![Link is on, with no other program yet](images/link.png)

1. Choose **Tools > Ableton Link** (`Ctrl+K`). The word Tempo turns into
   **Link** and the number of other programs found.
2. Press Play. Your pattern starts with the next bar of the others.

- The tempo belongs to everyone. Change it here and it changes everywhere, and
  the other way round. The tempo stored in your pattern stays as it is.
- Play and Stop are your own. With **Link: Share Play and Stop** they are
  shared with programs that have the same option switched on.
- If the number stays at 0, the firewall may be in the way. In a terminal:
  `sudo ufw allow 20808/udp`.

Link works in the window, the terminal and the browser version. In a DAW the
plugin follows the DAW instead.

## 17. In the terminal

`digitakt-tui` needs no graphical desktop. It runs on a plain console or over
SSH, and looks like Midnight Commander. The terminal must be at least 80 × 24
characters.

![The terminal version](images/tui-grid.png)

- A trig is two characters wide. The **first** shows the velocity by its shade,
  the **second** the chance: a 5 means 50 %.
- **Light blue** is a normal trig, **yellow** has its own note, **green** its own
  sample.
- The orange number beside a track is its own length.

The keys are the same as in the window, plus a few that replace the mouse:

| Key | What it does |
|---|---|
| `<` `>` | The track's own length |
| `#` | Pattern length |
| `1` to `8`, `r`, `o` | Play T1–T8, record, overdub |
| `+` `-` | Tempo |
| `[` `]` | Pattern number |
| `PgUp` `PgDn` | Page |
| `F1` to `F10` | As shown at the bottom of the screen |

`F9` opens the menus. If your terminal uses F1 or F10 itself, press `Esc` and
then the digit instead, 0 for F10. The mouse works too, where the terminal
passes it on.

![The Tools menu](images/tui-menu.png)

### Loading samples

`F7` shows two panels, your folders at the left and the slots at the right.

![Loading samples](images/tui-samples.png)

`Tab` changes sides. `Enter` on a file loads it into the marked slot and moves
both on by one, so pressing `Enter` repeatedly fills one slot after another.
`Space` plays the slot, `t` gives it to the selected track, `Del` empties it.

### What it does not have

The +Drive browser, slot shaping, phrase lanes, pattern chain, recording and OS
updates are in the window version only. Plugins do not run here either:
**Tools > M1-M8 to the MIDI Output** sends those tracks to external instruments
on channels 9 to 16.

### In scripts

```
digitakt-tui pattern.json --render out.wav --repeat 4
digitakt-tui 12 --midi out.mid
```

## 18. In the browser

Start `digitakt-web` and open the address it prints, normally
`http://localhost:8052`. `--open` does that for you. `Ctrl+C` stops it.

![The browser version](images/web.png)

**The sound comes out of the computer the program runs on**, not out of the
browser.

- Click or drag steps as in the window. The bar under the grid changes the
  selected step without a keyboard. Tick **track only**, or hold Shift, to give
  the selected track its own length.
- **Sample pool**: drop audio files on a slot, or press **Load**. **Use** gives
  the slot to the selected track.
- Several browsers can be open at once and show the same pattern.
- Audio device and sample rate are set in the settings of the window or
  terminal version.

It leaves out the same things as the terminal version.

**From a tablet or another computer:** start it with `--lan` and open one of the
other addresses it prints. There is no password. Anyone on the same network can
then change your patterns and send them to the Digitakt, so use it only on a
network you trust.

If you stop the program with unsaved patterns, it keeps them in a folder called
`Unsaved` with the date, inside `Documents/Digitakt Patterns`.

## 19. In a DAW

`Digitakt Pattern Editor.vst3` is the same editor as an instrument plugin. Copy
it to `~/.vst3` (macOS: `~/Library/Audio/Plug-Ins/VST3`, Windows:
`C:\Program Files\Common Files\VST3`; `--install` when building does that), let the DAW look for
new plugins, and put it on an instrument track.

![The editor as a plugin](images/vsti.png)

- **It follows the DAW**: tempo, position, play, stop and loop. Step 1 is on the
  first beat of the song. To let it run on its own, switch off **Tools > Follow
  the DAW's Transport**.
- **Playing it over MIDI**: channels 1 to 8 play the samples of T1 to T8, where
  note 60 is the original pitch. Channels 9 to 16 play the instruments on M1 to
  M8.
- **Recording**: with **Record** or **Overdub** on, those notes go into the
  steps.
- **MIDI out**: the notes of M1 to M8 leave on channels 9 to 16, for other
  instruments in the DAW.
- **Everything is saved with the project**: patterns, samples, shaping,
  instruments and their sounds, phrase lanes and chain. Samples are remembered
  by where their file is, so keep the files in place.

Sound device and sample rate are the DAW's, so the settings page leaves them
out. The Firmware tab and Quit are missing on purpose. The Digitakt is not
connected automatically: choose its port at the top, unless the DAW is using it.

## 20. What is saved, and what is not

| | Pattern file (Save 01) | `.syx` and the files beside it | Sent to the Digitakt |
|---|---|---|---|
| Steps, notes, velocity, length, sample locks | yes | yes | yes |
| Steps 65–128 | yes | yes | yes, in the next slot |
| Tempo, name, length | yes | yes | yes |
| Track lengths, restart | yes | yes | yes, up to 64 steps |
| Swing, shift, chance, cut groups | yes | yes | no |
| Samples loaded from files | yes, as file paths | no | no |
| Takes recorded into a slot | no | no | no |
| Which instruments are used | names only | no | no |
| Plugin sounds and settings | no | no | no |
| Slot shaping (ADSR, pitch, reverse) | no | no | no |
| Pattern chain and phrase lanes | no | no | no |

Whatever has three times "no" is lost when you quit. Export or record anything
built with it that you want to keep.

The plugin is the exception. A DAW project keeps every row of this table.

## 21. When something does not work

| Problem | Try this |
|---|---|
| No sound | **File > Settings...**: right output? Press **Test**. Are the sample tracks switched on? Is the pool loaded? |
| Crackling | Choose a larger buffer in the settings. On a Raspberry Pi see chapter 22 |
| Digitakt not in the port list | Check the USB cable and `USB CONFIG`. The list updates by itself |
| Digitakt stays at WAITING DATA | `INPUT FROM` must be MIDI+USB, in this project. The README has a section on this |
| The emulated Digitakt is not in the list | A real one is connected, or the setup is not done: **Tools > Set Up Emulated Digitakt...** |
| The emulated Digitakt stutters | Choose a larger buffer in the settings and close other programs. It needs a good part of one processor core |
| "It is already running in another window" | Another editor or digiemu has it on. Switch it off there |
| Download gets no answer | `OUTPUT TO` must include USB. Otherwise use Receive |
| A shortcut does nothing | Click into the grid first. In a text field the letters are typed instead |
| The program crashes with a plugin | Use **Generic parameter editor**. The README explains how to find the cause |
| Link finds nobody | Same network? Then the firewall: `sudo ufw allow 20808/udp` |
| The plugin does not play | Is the DAW running? See **Tools > Follow the DAW's Transport** |
| Anything else | **Help > Show Log File** opens the log |

The program was developed without a Digitakt attached. Everything that talks to
one was checked against simulated devices only, so keep a backup of projects
that matter to you.

## 22. What hardware it needs

| Version | Processor | Computer |
|---|---|---|
| Terminal | 1 GHz, 64-bit x86 or ARM, or 32-bit ARMv7 | 512 MB RAM, no graphics |
| Browser | the same | 512 MB RAM, and a browser on this or another device |
| Window | any dual core of the last ten years | 1 GB RAM, a screen of 1180 x 760 |
| VSTi | as the DAW needs | as the DAW needs |

The programs themselves take 10 to 30 MB. Each minute of samples in the pool adds
12 MB, or 24 MB when its slot is shaped. Hosted plugins need far more than the
editor does.

### Raspberry Pi

The terminal and browser versions are made for it, on Raspberry Pi OS Lite,
64-bit. A **Pi 4 with 1 GB** or more is the comfortable choice, a **Pi 3** or
**Zero 2 W** is enough, a Pi 5 is more than it needs. The first Pi, the Zero and
the Zero W are not recommended.

The Pi 5, 400, 500 and Zero 2 W have no headphone socket. Use a USB sound card,
HDMI, or the Digitakt itself over USB.

Without a screen, start `digitakt-web --lan` and work from a tablet or PC.

This has been run in an ARM emulator only, not on a real board. `./build.sh bench`
and `dist/dtk-bench` show how much of yours it takes. The README has the details.
