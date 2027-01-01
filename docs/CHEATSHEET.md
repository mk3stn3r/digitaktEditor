# Digitakt Pattern Editor – Cheat sheet

Small letter = down, capital (with Shift) = up. Inside the program, `F1` shows
the keys. On macOS, `Ctrl` in the window is Command.

## Step grid

Click into the grid first. These act on the selected step.

| Key | What it does |
|---|---|
| Arrow keys | Move. Past the edge turns the page |
| `Space` | Trig on / off |
| `n` / `N` | Note down / up |
| `v` / `V` | Velocity down / up |
| `l` / `L` | Note length down / up |
| `p` / `P` | Chance down / up by 5 % |
| `s` / `S` | Sample slot for this step: previous / next |
| `t` / `T` | Sample slot of the whole track: previous / next |
| `d` | Remove the step's own sample |
| `c` | Clear the step's note, velocity, length and sample |
| `C` | Clear the whole track |

## Mouse

| Action | What it does |
|---|---|
| Click a step | Trig on / off |
| Drag over steps | Paint or erase trigs |
| Right-click a step | Chance: 100, 75, 50, 25, 10 % |
| Click a track name | Select the track |
| Click the number beside it | Choose the track's sample |
| `Shift` + change Length | Length of the selected track only |
| Click a digit, upper / lower half | Pattern number up / down |
| Wheel over the digits | Pattern number one by one |
| Double-click a pool slot | Hear the sample |
| Double-click a +Drive sample | Assign it to a project slot |
| Double-click an instrument | Open its window |
| Click / right-click a phrase cell | On or off / number of repeats |
| Drop files on a pool slot | Load samples |
| Drop files on the +Drive list | Upload samples |

## Play and device

| Key | What it does |
|---|---|
| `F5` | Play / stop |
| `1` … `8` | Play T1–T8 |
| `r` | Record notes: a track you play starts over |
| `o` | Overdub: notes are added |
| `Ctrl+L` | Loop on / off |
| `Ctrl+K` | Ableton Link on / off |
| `Ctrl+D` | Download from the Digitakt / stop |
| `Ctrl+R` | Receive from the Digitakt / stop and load |
| `Ctrl+U` | Send to the Digitakt |
| Tools > Emulated Digitakt | Shows it, when no real one is connected. Close it: off |

## File

| Key | What it does |
|---|---|
| `Ctrl+B` | Save as Pattern 01–99 (JSON) |
| `Ctrl+S` | Save the `.syx` |
| `Ctrl+Shift+S` | Save the `.syx` under another name |
| `Ctrl+N` / `Ctrl+O` | New / open |
| `Ctrl+I` | Import MIDI |
| `Ctrl+E` | Export MIDI |
| `Ctrl+Shift+E` | Export WAV |
| `Ctrl+,` | Settings |
| `Ctrl+Q` | Quit |

## Edit

| Key | What it does |
|---|---|
| `Ctrl+Z` | Undo |
| `Ctrl+Y` or `Ctrl+Shift+Z` | Redo |
| `Ctrl+G` | Groove window |

## View and window

| Key | What it does |
|---|---|
| `Ctrl+1` | Pattern |
| `Ctrl+2` | +Drive samples |
| `Ctrl+3` | Sample pool |
| `Ctrl+4` | Instruments |
| `Ctrl+5` | Arrange |
| `Ctrl+6` | Record |
| `Ctrl+7` | Firmware |
| `Ctrl+8` | Remote |
| `Alt+1` … `Alt+4` | Steps 1–32, 33–64, 65–96, 97–128 |
| `F11` | Full screen |
| `Ctrl+M` | Minimise |
| `Ctrl+H` | Hide or show the instrument windows |
| `F1` | List of shortcuts |

## Reading the grid

| Sign | Meaning |
|---|---|
| Blue / amber | Normal trig / trig with its own note |
| Height of the fill | Velocity |
| Green strip with a number | The step's own sample slot |
| White dots | Chance below 100 %. Fewer dots, less likely |
| Orange number and line | The track has its own length |
| Page: bright / dim / outline | On screen / in the pattern / beyond its end |
| Digits bright / dim | Pattern saved / empty |
| Star | Unsaved changes |

## Terminal: extra keys

The step grid keys are the same. These come on top or differ.

| Key | What it does |
|---|---|
| `<` / `>` | Track's own length |
| `#` | Pattern length |
| `+` / `-` | Tempo |
| `[` / `]` | Pattern 01–99 |
| `PgUp` / `PgDn` | Page |
| `Tab` | Between T and M tracks |
| `Ctrl+W` | Export WAV |

## Terminal: function keys

| Key | What it does |
|---|---|
| `F1` | Help |
| `F2` | Save pattern 01–99 |
| `F3` | List of patterns |
| `F4` | Groove |
| `F5` | Play / stop |
| `F6` | Next page |
| `F7` | Samples / grid |
| `F8` | Clear track |
| `F9` | Menus |
| `F10` | Quit |
| `Esc` then a digit | The same, if F1 or F10 is taken |

## Terminal: samples (F7)

| Key | What it does |
|---|---|
| `Tab` | Folder / slots |
| `Enter` | Load the file, go to the next slot |
| `Space` | Hear the slot |
| `t` | Give it to the selected track |
| `Del` | Empty the slot |

## Browser

The step grid keys, `F5`, `Ctrl+Z`, `Y`, `G`, `L`, `K`, `O` and `Alt+1` … `Alt+4` are as in the window. Others belong to the browser. These differ:

| Key | What it does |
|---|---|
| `Ctrl+S` | Save pattern 01–99 |
| `<` / `>` | Track's own length |
| `PgUp` / `PgDn` | Page |

## Starting them

| Command | What it does |
|---|---|
| `digitakt-tui 5` | Terminal, with pattern 05 |
| `digitakt-web --open` | Browser version, opens the page |
| `digitakt-web --lan` | Also for a tablet. No password |
| `digiemu` | Only the emulated Digitakt (`./build.sh digiemu-standalone`) |

## On the emulated Digitakt

Hold them: `F` and a click on PLAY is FUNC + PLAY.

| Key | What it does |
|---|---|
| `F` `P` `B` `T` | FUNC, PTN, BANK, TRK |
| `M` `R` `S` `Space` | TEMPO, REC, STOP, PLAY |
| `1`–`8` / `Ctrl+1`–`8` | Steps 1–8 / 9–16 (browser: `Shift`) |
| `Enter` `Backspace` | YES, NO |
| `Esc` | Let go of all |
