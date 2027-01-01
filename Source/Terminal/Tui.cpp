#include "Tui.h"

#include "../EmulatorSend.h"

#include "../Log.h"

using namespace term;

namespace
{
    constexpr int steps = 32, pages = 4, labelWidth = 12;
    const char* const menuTitles[] = { "File", "Edit", "View", "Tools", "Window", "Help" };
    constexpr int numMenus = 6;

    juce::String u (const char* text) { return juce::String::fromUTF8 (text); }
    juce::String two (int n) { return juce::String (n).paddedLeft ('0', 2); }
    juce::String shorten (const juce::String& s, int w)
        { return s.length() <= w ? s : s.substring (0, w - 1) + "~"; }
    constexpr int control (char letter) { return letter - 64; }
}

int Tui::cellX (int column) { return 1 + labelWidth + 1 + column * 2 + column / 16; }
int Tui::trackY (int t)     { return t < 8 ? t : t + 1; }

//==============================================================================
void Tui::run (const std::atomic<bool>& quitRequested)
{
    session.openAudio();
    session.refreshPorts();
    if (session.audioError.isNotEmpty())
        session.say ("No audio output: " + session.audioError + ". Editing works without it.", true);

    auto scanned = juce::Time::getMillisecondCounter();
    auto live = [this, &scanned]
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
        session.regular();
        if (const auto now = juce::Time::getMillisecondCounter(); now - scanned >= 2000)
        {
            scanned = now;
            session.refreshPorts();
        }
    };
    term::background = live;
    readDirectory (juce::File::getCurrentWorkingDirectory());

    // The picture changes with a key, with a step, or - a download, a device,
    // Link - now and then. Anything else would be drawing the same again.
    bool changed = true;
    int64_t shown = -1;
    auto drawn = juce::Time::getMillisecondCounter();
    while (! quitting)
    {
        const bool playing = session.engine.isPlaying();
        const auto since = playing ? session.engine.stepsSinceStart() : (int64_t) -1;
        const auto now = juce::Time::getMillisecondCounter();
        const bool emulator = view == View::emulator;
        if (changed || since != shown || now - drawn >= (emulator ? 50u : 200u))
        {
            draw();
            shown = since;
            drawn = now;
        }
        const auto e = read (playing || emulator ? 15 : 30);
        live();
        releaseKeys();
        changed = e.key != none;
        if (changed) handle (e);
        if (quitRequested.load()) break;        // the terminal is going away
    }
    term::background = nullptr;
}

//== drawing ===================================================================
void Tui::draw()
{
    if (width() < 80 || height() < 24)
    {
        fill (0, 0, width(), height(), panel);
        put (1, 1, "This needs 80 x 24 characters,", panelBright);
        put (1, 2, "here are " + juce::String (width()) + " x " + juce::String (height()) + ".", panelBright);
        return;
    }
    drawTop();
    if (view == View::grid) drawGrid(); else if (view == View::samples) drawSamples(); else drawEmulator();
    drawBottom();
}

void Tui::drawTop()
{
    fill (0, 0, width(), 1, menuBar);
    int x = 2;
    for (auto* t : menuTitles)
    {
        put (x, 0, t, menuBar);
        put (x, 0, juce::String (t).substring (0, 1), menuHot);
        x += (int) std::strlen (t) + 4;
    }
    const auto& link = session.link;
    juce::String right = session.engine.isPlaying() ? u (glyph ("►", ">")) + " " : juce::String ("  ");
    right << juce::String (session.tempo(), 1) << " BPM";
    if (link.enabled()) right = "Link " + juce::String (link.peers()) + "  " + right;
    put (width() - right.length() - 1, 0, right, menuBar);
}

void Tui::drawGrid()
{
    auto* p = session.pattern();
    const int bottom = height() - 4;            // the frame's last line
    fill (0, 1, width(), bottom, panel);
    box (0, 1, width(), bottom, frame);
    if (p == nullptr) return;

    // The number, as the LED digits of the other versions.
    const auto info = session.info (session.number());
    put (2, 1, " " + two (session.number()) + " ", info.stored ? led : ledDim, info.stored);
    put (7, 1, " " + juce::String (p->name()).trim() + (info.unsaved ? " * " : " "), panelBright);
    const auto length = " " + juce::String (p->length()) + " steps ";
    put (width() - length.length() - 2, 1, length, frame);

    const auto mode = session.live.mode();
    const bool lit[] = { session.engine.isPlaying(), false, mode == LiveRecorder::Mode::record, mode == LiveRecorder::Mode::overdub };
    const char* const signs[] = { glyph ("►", ">"), glyph ("■", "#"), glyph ("●", "o"), glyph ("●", "o") };
    const char* const words[] = { " Play ", " Stop ", " Rec ", "+Dub " };
    for (int i = 0, x = transportX(); i < 4; x += transportWidth (i++))
        put (x, 1, " " + u (signs[i]) + words[i], ! lit[i] ? panelBright : i == 0 ? menuCursor : error);

    const auto& pk = p->patternKit();
    auto& groove = session.groove();
    const int playing = session.engine.currentStep();
    const auto since = session.engine.stepsSinceStart();
    const auto upright = u (glyph ("│", "|"));

    put (2, 2, "Track Slot", panelDim);
    for (int c = 0; c < steps; ++c)
    {
        const int s = page * steps + c;
        if (c % 4 == 0) put (cellX (c), 2, juce::String (s + 1), c % 16 == 0 ? panelBright : panelDim);
    }

    for (int t = 0; t < 16; ++t)
    {
        const int y = gridTop() + trackY (t);
        const bool current = t == track;
        const int own = groove.tracks[(size_t) t].length;
        put (2, y, juce::String (dtk::trackLabel (t)), current ? panelBright : panel, current);
        if (t < 8) put (5, y, juce::String (p->sampleSlot (t)).paddedLeft (' ', 3), panelDim);
        if (own > 0) put (9, y, juce::String (own).paddedLeft (' ', 3), orange, true);
        put (1 + labelWidth, y, upright, frame);
        put (cellX (16) - 1, y, upright, panelDim);

        const int length_ = groove.trackLength (t, p->length());
        const int head = playing < 0 ? -1 : dtk::Groove::stepFor (groove, t, playing, since, p->length());

        for (int c = 0; c < steps; ++c)
        {
            const int s = page * steps + c;
            const bool in = s < p->length();
            juce::String text = in ? u (glyph (c % 4 == 0 ? "∙ " : "· ", c % 4 == 0 ? "+ " : ". ")) : "  ";
            Role r = c % 4 == 0 ? panel : panelDim;

            if (pk.trigAt (t, s))
            {
                const int v = pk.lockAt (t, "velocity", s)
                                  .value_or (pk.pattern.tracks[(size_t) t].defaultVelocity());
                const char* shade = v >= 96 ? glyph ("█", "#") : v >= 64 ? glyph ("▓", "X")
                                  : v >= 32 ? glyph ("▒", "x") : glyph ("░", "-");
                const double chance = groove.tracks[(size_t) t].probabilityAt (s);
                // Tens of a percent: 5 is 50 %.
                text = u (shade) + (chance >= 1.0 ? u (shade)
                                                  : juce::String (juce::jlimit (0, 9, (int) (chance * 10.0 + 0.01))));
                r = pk.sampleLockAt (t, s).has_value() ? trigSample
                  : pk.lockAt (t, "note", s).has_value() ? trigNote : trig;
                if (! in || s >= length_) r = panelDim;
            }
            else if (own > 0 && s == own) { text = upright + " "; r = orange; }

            const bool selected = current && s == step;
            if (selected)       r = cursor;
            else if (s == head) r = playhead;
            // A full block hides the colour behind it, so here a trig is a square.
            if ((selected || s == head) && pk.trigAt (t, s))
                text = u (glyph ("■", "#")) + (juce::CharacterFunctions::isDigit (text[1])
                                                   ? text.substring (1) : u (glyph ("■", "#")));
            put (cellX (c), y, text, r);
        }
    }
    rule (0, gridTop() + 8, width(), frame);

    // The pages, at the right under M8.
    const int pageRow = gridTop() + 17;
    if (pageRow < bottom) rule (0, pageRow, width(), frame);
    static const char* const names[] = { " 1-32 ", " 33-64 ", " 65-96 ", " 97-128 " };
    int x = width() - 32;
    for (int i = 0; i < pages; ++i)
    {
        put (x, pageRow, names[i], i == page ? orangeBox : i * steps < p->length() ? orange : panelDim);
        x += (int) std::strlen (names[i]) + 1;
    }
    if (page * steps >= p->length())
        put (2, pageRow, " Beyond the end. # sets the length ", panelBright);

    if (bottom - pageRow > 2) drawPool (pageRow + 1, bottom - pageRow - 1);
}

/** On a tall terminal: what the slots hold, in columns. */
void Tui::drawPool (int y, int h)
{
    const int columns = juce::jmax (1, (width() - 4) / 25);
    int n = 0;
    for (int s = 1; s <= SamplePool::lastUsableSlot && n < columns * h; ++s)
    {
        if (session.pool.slot (s).empty()) continue;
        put (2 + (n % columns) * 25, y + n / columns, juce::String (s).paddedLeft (' ', 3), panelDim);
        put (6 + (n % columns) * 25, y + n / columns, shorten (session.pool.slot (s).name, 20), panel);
        ++n;
    }
    if (n == 0) put (2, y, "No samples loaded - F7 loads some.", panelDim);
}

/** Two panels, as in MC: a folder at the left, the slots at the right. */
void Tui::drawSamples()
{
    const int h = height() - 4, half = width() / 2, rows = h - 3;
    fill (0, 1, width(), h, panel);
    box (0, 1, half, h, frame, Line::single, shorten (directory.getFullPathName(), half - 6),
         poolFocused ? frame : cursor);
    box (half, 1, width() - half, h, frame, Line::single,
         "Samples " + juce::String (session.pool.numLoaded()) + "/127", poolFocused ? cursor : frame);
    put (2, 2, "Name", panelBright);
    put (half - 9, 2, "Size", panelBright);
    put (half + 2, 2, "Slot Name", panelBright);
    put (width() - 9, 2, "Length", panelBright);

    entryScroll = juce::jlimit (juce::jmax (0, entry - rows + 1), entry, entryScroll);
    for (int i = 0; i < rows && entryScroll + i <= entries.size(); ++i)
    {
        const int n = entryScroll + i;          // 0 is ".."
        const bool here = n == entry;
        const Role r = here ? (poolFocused ? cursorOff : cursor) : panel;
        const bool folder = n <= numFolders;
        const auto name = n == 0 ? juce::String ("/..")
                                 : (folder ? "/" : " ") + entries[n - 1].getFileName();
        field (1, 3 + i, half - 2, " " + shorten (name, half - 13), r, folder && ! here);
        const auto size = n == 0 ? juce::String ("UP--DIR") : folder ? juce::String()
                        : juce::String (entries[n - 1].getSize() / 1024) + "K";
        put (half - 2 - size.length(), 3 + i, size, r);
    }

    std::vector<bool> used (SamplePool::numSlots, false);
    if (auto* p = session.pattern())
        for (int t = 0; t < 8; ++t)
        {
            if (const int s = p->sampleSlot (t); s > 0 && s < 128) used[(size_t) s] = true;
            for (int i = 0; i < p->stepCount(); ++i)
                if (const auto l = p->sampleLock (t, i); l && *l > 0 && *l < 128) used[(size_t) *l] = true;
        }
    poolScroll = juce::jlimit (juce::jmax (1, slot - rows + 1), slot, poolScroll);
    for (int i = 0; i < rows && poolScroll + i <= SamplePool::lastUsableSlot; ++i)
    {
        const int s = poolScroll + i;
        const auto& sample = session.pool.slot (s);
        const Role r = s == slot ? (poolFocused ? cursor : cursorOff)
                     : used[(size_t) s] ? trigSample : sample.empty() ? panelDim : panel;
        field (half + 1, 3 + i, width() - half - 2, juce::String (s).paddedLeft (' ', 4) + "  "
               + (sample.empty() ? juce::String ("-") : shorten (sample.name, width() - half - 18)), r);
        if (! sample.empty())
        {
            const auto length = juce::String (sample.seconds(), 2) + " s";
            put (width() - 2 - length.length(), 3 + i, length, r);
        }
    }
}

void Tui::drawBottom()
{
    const int y = height() - 3;
    juce::String line;
    if (view == View::samples)
        line = "Tab other panel  Enter load  Space hear  t use for track "
             + juce::String (dtk::trackLabel (track)) + "  Del empty  F7 back";
    else if (view == View::emulator)
        line = "Knobs asdfghjk up, ASDFGHJK down, z Z level. FUNC waits for a key. Esc back";
    else if (auto* p = session.pattern())
    {
        const auto s = p->get (track, step);
        const auto& tr = p->patternKit().pattern.tracks[(size_t) track];
        auto value = [] (const std::optional<int>& v, int fallback)
            { return v ? juce::String (*v) : "(" + juce::String (fallback) + ")"; };
        line << dtk::trackLabel (track) << " step " << step + 1 << "  " << (s.trig ? "ON " : "off")
             << "  note " << value (s.note, tr.defaultNote())
             << " " << dtk::noteName (s.note.value_or (tr.defaultNote()))
             << "  vel " << value (s.velocity, tr.defaultVelocity())
             << "  len " << (s.length ? juce::String (*s.length) : juce::String ("-"))
             << "  chance " << juce::roundToInt (session.groove().tracks[(size_t) track].probabilityAt (step) * 100.0)
             << "%";
        if (track < 8)
        {
            const int plays = s.sampleLock.value_or (p->sampleSlot (track));
            line << "  sample " << (s.sampleLock ? juce::String (plays) : "(" + juce::String (plays) + ")");
            if (SamplePool::isUsableSlot (plays)) line << " " << session.pool.slot (plays).name;
        }
    }
    field (0, y, width(), " " + line, status);
    field (0, y + 1, width(), " " + session.status, session.statusIsError ? error : dialogFocus);

    static const char* const names[] = { "Help", "Save", "Load", "Groove", "Play", "Page",
                                         "Sample", "Clear", "Menu", "Quit" };
    const int each = width() / 10;
    fill (0, y + 2, width(), 1, keyNumber);
    for (int i = 0; i < 10; ++i)
    {
        juce::String name = names[i];
        if (i == 4 && session.engine.isPlaying()) name = "Stop";
        if (i == 6 && view == View::samples)      name = "Grid";
        if (view == View::emulator)               name = emulatorKeyName (i);
        const juce::String number (i + 1);
        put (i * each, y + 2, number, keyNumber, true);
        field (i * each + number.length(), y + 2, each - number.length() - (i < 9 ? 1 : 0), shorten (name, 7), keyLabel);
    }
}

//== input =====================================================================
void Tui::handle (const Event& e)
{
    if (e.key == mouse)
    {
        if (e.y == 0)
        {
            int x = 2;
            for (int i = 0; i < numMenus; ++i)
            {
                const int w = (int) std::strlen (menuTitles[i]);
                if (e.x >= x - 1 && e.x <= x + w) { openMenu (i); return; }
                x += w + 4;
            }
        }
        else if (e.y == height() - 1)
        {
            const int i = juce::jmin (9, e.x / (width() / 10));
            if (view == View::emulator) emulatorKey (f1 + i); else perform ((Action) (actHelp + i));
        }
        else if (view == View::grid) clickGrid (e.x, e.y);
        else if (view == View::samples) clickSamples (e.x, e.y);
        else                         clickEmulator (e.x, e.y);
        return;
    }
    // All the keys are the Digitakt's then; the menus are a click away.
    if (view == View::emulator && emulatorKey (e.key)) return;
    if (e.key >= f1 && e.key < f1 + 10) { perform ((Action) (actHelp + e.key - f1)); return; }

    switch (e.key)
    {
        case control ('Z'): perform (actUndo); return;
        case control ('Y'): perform (actRedo); return;
        case control ('B'): perform (actSaveNumber); return;
        case control ('S'): perform (actSaveSyx); return;
        case control ('O'): perform (actOpen); return;
        case control ('N'): perform (actNew); return;
        case control ('G'): perform (actGroove); return;
        case control ('L'): perform (actLoop); return;
        case control ('K'): perform (actLink); return;
        case control ('D'): perform (actDownload); return;
        case control ('R'): perform (actReceive); return;
        case control ('U'): perform (actSend); return;
        case control ('E'): perform (actExportMidi); return;
        case control ('W'): perform (actExportWav); return;
        case control ('Q'): perform (actQuit); return;
        case '[': session.selectNumber (session.number() - 1); return;
        case ']': session.selectNumber (session.number() + 1); return;
        case '+': case '=': session.setTempo (std::floor (session.tempo()) + 1.0); return;
        case '-': session.setTempo (std::ceil (session.tempo()) - 1.0); return;
        default: break;
    }
    if (view == View::grid) gridKey (e.key); else if (view == View::samples) samplesKey (e.key);
}

void Tui::select (int t, int s)
{
    track = juce::jlimit (0, 15, t);
    step  = juce::jlimit (0, steps * pages - 1, s);
    page  = step / steps;
    session.selectedTrack.store (track);
}

void Tui::bump (const char* field, int by)
{
    auto& p = *session.pattern();
    const auto now = p.get (track, step);
    const auto& tr = p.patternKit().pattern.tracks[(size_t) track];
    const juce::String f (field);
    session.aboutToEdit();
    if (f == "note")
    {
        p.setNote (track, step, juce::jlimit (0, 127, now.note.value_or (tr.defaultNote()) + by));
        if (! now.trig) p.setTrig (track, step, true);
    }
    else if (f == "velocity")
        p.setVelocity (track, step, juce::jlimit (0, 127, now.velocity.value_or (tr.defaultVelocity()) + by));
    else
        p.setStepLength (track, step, juce::jlimit (1, 127, now.length.value_or (14) + by));
    session.edited();
}

void Tui::cycleSample (int by)
{
    if (track >= 8) { session.say ("MIDI tracks have no samples."); return; }
    auto& p = *session.pattern();
    session.aboutToEdit();
    const auto now = p.sampleLock (track, step);
    const int next = now ? *now + by : by > 0 ? 1 : 127;
    const bool ok = p.setSampleLock (track, step, next < 1 || next > 127 ? std::nullopt
                                                                         : std::optional<int> (next));
    if (! ok) { session.say ("All 80 lock lanes of this pattern are in use.", true); return; }
    if (! p.get (track, step).trig) p.setTrig (track, step, true);
    session.edited();
}

void Tui::changeTrackLength (int by)
{
    auto& p = *session.pattern();
    auto& g = session.groove();
    const int now = g.trackLength (track, p.length());
    const int next = juce::jlimit (1, 128, now + by);
    session.aboutToEdit();
    g.tracks[(size_t) track].length = next == p.length() ? 0 : next;
    session.edited();
    session.say (juce::String (dtk::trackLabel (track))
                 + (next == p.length() ? " follows the pattern again."
                                       : " loops every " + juce::String (next) + " steps."));
}

bool Tui::gridKey (int key)
{
    auto* p = session.pattern();
    if (p == nullptr) return false;
    auto change = [this] (auto&& edit) { session.aboutToEdit(); edit(); session.edited(); };

    switch (key)
    {
        case left:     select (track, step - 1); return true;
        case right:    select (track, step + 1); return true;
        case up:       select (track - 1, step); return true;
        case down:     select (track + 1, step); return true;
        case pageDown: select (track, juce::jmin (127, step + steps)); return true;
        case pageUp:   if (step >= steps) select (track, step - steps); return true;
        case home:     select (track, page * steps); return true;
        case end:      select (track, page * steps + steps - 1); return true;
        case tab:      select ((track + 8) % 16, step); return true;
        case enter:
        case ' ':      change ([&] { p->setTrig (track, step, ! p->get (track, step).trig); }); return true;
        case 'n': bump ("note", -1); return true;
        case 'N': bump ("note", 1); return true;
        case 'v': bump ("velocity", -1); return true;
        case 'V': bump ("velocity", 1); return true;
        case 'l': bump ("length", -1); return true;
        case 'L': bump ("length", 1); return true;
        case 's': cycleSample (-1); return true;
        case 'S': cycleSample (1); return true;
        case 'd': change ([&] { p->setSampleLock (track, step, std::nullopt); }); return true;
        case 'p': case 'P':
            change ([&]
            {
                auto& t = session.groove().tracks[(size_t) track];
                const int now = juce::roundToInt (t.probabilityAt (step) * 100.0);
                t.setProbability (step, juce::jlimit (0, 100, now + (key == 'P' ? 5 : -5)) / 100.0);
            });
            return true;
        case 't': case 'T':
            if (track >= 8) { session.say ("MIDI tracks have no samples."); return true; }
            change ([&] { p->setSampleSlot (track, juce::jlimit (0, 127, p->sampleSlot (track)
                                                                         + (key == 'T' ? 1 : -1))); });
            return true;
        case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8':
        {
            // A terminal does not say when a key is let go. One that is held
            // repeats faster than anybody plays.
            const auto now = juce::Time::getMillisecondCounter();
            if (key != lastPad || now - lastPadAt > 60) session.pad (key - '1');
            lastPad = key;
            lastPadAt = now;
            return true;
        }
        case 'r': case 'R': perform (actRecord); return true;
        case 'o': case 'O': perform (actOverdub); return true;
        case 'c': perform (actClearStep); return true;
        case 'C': perform (actClearTrack); return true;
        case '<': changeTrackLength (-1); return true;
        case '>': changeTrackLength (1); return true;
        case '#': editLength(); return true;
        default: return false;
    }
}

void Tui::clickGrid (int x, int y)
{
    const int pageRow = gridTop() + 17;
    if (y == pageRow && x >= width() - 32)
    {
        const int at = x - (width() - 32);
        select (track, (at < 7 ? 0 : at < 15 ? 1 : at < 23 ? 2 : 3) * steps + step % steps);
        return;
    }
    if (y == 1 && x >= 2 && x < 6) { pickNumber(); return; }
    if (y == 1)
    {
        static const Action actions[] = { actStart, actStop, actRecord, actOverdub };
        for (int i = 0, at = transportX(); i < 4; at += transportWidth (i++))
            if (x >= at && x < at + transportWidth (i)) { perform (actions[i]); return; }
    }
    const int row = y - gridTop();
    if (row < 0 || row == 8 || row > 16) return;
    const int t = row < 8 ? row : row - 1;
    for (int c = 0; c < steps; ++c)
        if (x >= cellX (c) && x < cellX (c) + 2)
        {
            select (t, page * steps + c);
            gridKey (' ');
            return;
        }
    if (x <= labelWidth) select (t, step);
}

//== samples ===================================================================
void Tui::readDirectory (const juce::File& dir, const juce::String& highlight)
{
    directory = dir;
    entries = dir.findChildFiles (juce::File::findDirectories | juce::File::ignoreHiddenFiles, false);
    entries.sort();
    numFolders = entries.size();
    auto files = dir.findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, false,
                                     "*.wav;*.WAV;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    files.sort();
    entries.addArray (files);
    entry = entryScroll = 0;
    for (int i = 0; i < entries.size(); ++i)
        if (entries[i].getFileName() == highlight) entry = i + 1;
}

void Tui::loadHighlighted()
{
    if (entry == 0)               { readDirectory (directory.getParentDirectory(), directory.getFileName()); return; }
    const auto file = entries[entry - 1];
    if (entry <= numFolders)      { readDirectory (file); return; }
    if (! session.loadSample (slot, file)) return;
    // Ready for the next one, which makes filling the pool a matter of Enter.
    entry = juce::jmin (entries.size(), entry + 1);
    slot  = juce::jmin (SamplePool::lastUsableSlot, slot + 1);
}

bool Tui::samplesKey (int key)
{
    const int rows = height() - 7;
    int& at = poolFocused ? slot : entry;
    const int low = poolFocused ? 1 : 0, high = poolFocused ? SamplePool::lastUsableSlot : entries.size();
    switch (key)
    {
        case tab: case backTab: case left: case right: poolFocused = ! poolFocused; return true;
        case up:       at = juce::jmax (low, at - 1); return true;
        case down:     at = juce::jmin (high, at + 1); return true;
        case pageUp:   at = juce::jmax (low, at - rows); return true;
        case pageDown: at = juce::jmin (high, at + rows); return true;
        case home:     at = low; return true;
        case end:      at = high; return true;
        case escape:   view = View::grid; return true;
        case backspace: if (! poolFocused) readDirectory (directory.getParentDirectory(), directory.getFileName()); return true;
        case enter:    if (poolFocused) session.engine.triggerAudition (slot); else loadHighlighted(); return true;
        case ' ':      session.engine.triggerAudition (slot); return true;
        case del:
            session.pool.clearSlot (slot);
            session.poolChanged();
            session.say ("Slot " + juce::String (slot) + " is empty.");
            return true;
        case 't':
            if (track >= 8) { session.say ("MIDI tracks have no samples."); return true; }
            session.aboutToEdit();
            session.pattern()->setSampleSlot (track, slot);
            session.edited();
            session.say (juce::String (dtk::trackLabel (track)) + " plays slot " + juce::String (slot) + ".");
            return true;
        default: return false;
    }
}

void Tui::clickSamples (int x, int y)
{
    const int row = y - 3;
    if (row < 0 || row >= height() - 7) return;
    const bool right_ = x >= width() / 2;
    if (right_)
    {
        const int s = poolScroll + row;
        if (s > SamplePool::lastUsableSlot) return;
        if (poolFocused && s == slot) session.engine.triggerAudition (slot);
        slot = s;
    }
    else
    {
        const int n = entryScroll + row;
        if (n > entries.size()) return;
        const bool again = ! poolFocused && n == entry;
        entry = n;
        if (again) loadHighlighted();
    }
    poolFocused = right_;
}

//== menus =====================================================================
std::vector<Tui::MenuItem> Tui::menu (int index)
{
    auto& s = session;
    const bool out = s.outputIndex >= 0;
    const auto remote = s.engine.remoteConfig();
    const MenuItem line { {}, {}, actNone, -1, false };
    switch (index)
    {
        case 0: return {
            { "New", "Ctrl+N", actNew, -1, true },
            { "Open...", "Ctrl+O", actOpen, -1, true }, line,
            { "Save as Pattern " + two (s.number()), "F2", actSaveNumber, -1, true },
            { "Load a Pattern...", "F3", actLoadNumber, -1, true },
            { "Save .syx", "Ctrl+S", actSaveSyx, -1, true },
            { "Save .syx As...", "", actSaveSyxAs, -1, true }, line,
            { "Import MIDI...", "", actImportMidi, -1, true },
            { "Export MIDI...", "Ctrl+E", actExportMidi, -1, true },
            { "Export WAV...", "Ctrl+W", actExportWav, -1, true }, line,
            { "Settings...", "", actSettings, -1, true },
            { "Quit", "F10", actQuit, -1, true } };
        case 1: return {
            { "Undo", "Ctrl+Z", actUndo, -1, s.canUndo() },
            { "Redo", "Ctrl+Y", actRedo, -1, s.canRedo() }, line,
            { "Name...", "", actName, -1, true },
            { "Tempo...", "+ -", actTempo, -1, true },
            { "Pattern Length...", "#", actLength, -1, true },
            { "Track Length...", "< >", actTrackLength, -1, true },
            { "Groove...", "F4", actGroove, -1, true }, line,
            { "Clear Step", "c", actClearStep, -1, true },
            { "Clear Track", "F8", actClearTrack, -1, true } };
        case 2: return {
            { "Pattern", "", actPattern, view == View::grid, true },
            { "Samples", "F7", actSamples, view == View::samples, true }, line,
            { "Steps 1-32", "", actPage1, page == 0, true },
            { "Steps 33-64", "", actPage2, page == 1, true },
            { "Steps 65-96", "", actPage3, page == 2, true },
            { "Steps 97-128", "", actPage4, page == 3, true } };
        case 3: {
            std::vector<MenuItem> m {
                { s.engine.isPlaying() ? "Stop" : "Play", "F5", actPlay, -1, true },
                { "Record Notes", "r", actRecord, s.live.mode() == LiveRecorder::Mode::record, true },
                { "Overdub Notes", "o", actOverdub, s.live.mode() == LiveRecorder::Mode::overdub, true },
                { "Loop", "Ctrl+L", actLoop, s.engine.isLooping(), true }, line };
            if (LinkSync::available())
            {
                m.push_back ({ "Ableton Link", "Ctrl+K", actLink, s.link.enabled(), true });
                m.push_back ({ "Link: Share Play and Stop", "", actLinkTransport, s.link.startStopSync(), true });
                m.push_back (line);
            }
            m.insert (m.end(), {
                { s.downloading() ? "Stop Download" : "Download from Digitakt...", "Ctrl+D", actDownload, -1, true },
                { s.receiving() ? "Stop Receiving and Load" : "Receive from Digitakt", "Ctrl+R", actReceive, -1, true },
                { "Send to Digitakt...", "Ctrl+U", actSend, -1, out }, line,
                { "Drive the Digitakt Live", "", actDrive, remote.enabled, out },
                { "M1-M8 to the MIDI Output", "", actMidiOut, remote.sendMidiTracks, out }, line,
                { "Emulated Digitakt", "", actEmulator, session.emulatorOn(), true },
                { "Switch Emulated Digitakt Off", "", actEmulatorOff, -1, session.emulatorOn() },
                { "Set Up Emulated Digitakt...", "", actEmulatorSetup, -1, ! session.emulatorOn() } });
            return m;
        }
        case 4: return { { "Refresh the Screen", "", actRefresh, -1, true } };
        default: return {
            { "Keyboard Shortcuts", "F1", actShortcuts, -1, true },
            { "Show Log File", "", actLog, -1, true }, line,
            { "About", "", actAbout, -1, true } };
    }
}

void Tui::openMenu (int index)
{
    int at = 0;
    for (;;)
    {
        draw();
        const auto items = menu (index);
        int x = 1;
        for (int i = 0; i < index; ++i) x += (int) std::strlen (menuTitles[i]) + 4;
        put (x, 0, " " + juce::String (menuTitles[index]) + " ", menuCursor, true);

        int nameW = 0, keyW = 0;
        for (const auto& i : items)
        {
            nameW = juce::jmax (nameW, i.name.length());
            keyW  = juce::jmax (keyW, i.key.length());
        }
        const int w = nameW + keyW + 8;
        x = juce::jmin (x, width() - w - 2);
        fill (x, 1, w, (int) items.size() + 2, menuBar);
        box (x, 1, w, (int) items.size() + 2, menuItem);
        shadow (x, 1, w, (int) items.size() + 2);
        for (int i = 0; i < (int) items.size(); ++i)
        {
            const auto& item = items[(size_t) i];
            if (item.name.isEmpty()) { rule (x, 2 + i, w, menuItem); continue; }
            const auto text = juce::String (item.tick == 1 ? "x" : " ") + " " + item.name.paddedRight (' ', nameW)
                            + "  " + item.key.paddedRight (' ', keyW) + " ";
            field (x + 1, 2 + i, w - 2, " " + text, i == at ? menuCursor : item.enabled ? menuItem : menuBar,
                   item.enabled);
        }

        Event e;
        do { e = read (15); if (term::background) term::background(); } while (e.key == none);

        auto move = [&] (int by)
        {
            do at = (at + by + (int) items.size()) % (int) items.size();
            while (items[(size_t) at].name.isEmpty());
        };
        auto choose = [&] (int i)
        {
            if (items[(size_t) i].enabled) { draw(); perform (items[(size_t) i].action); return true; }
            session.say (index == 3 ? "That needs a MIDI output: File > Settings." : "Not possible right now.");
            return true;
        };
        if (e.key == escape || e.key == f1 + 8 || e.key == f1 + 9) return;
        if (e.key == down)  move (1);
        if (e.key == up)    move (-1);
        if (e.key == home)  at = 0;
        if (e.key == right) { index = (index + 1) % numMenus; at = 0; }
        if (e.key == left)  { index = (index + numMenus - 1) % numMenus; at = 0; }
        if (e.key == enter) { choose (at); return; }
        if (e.key == mouse)
        {
            if (e.y >= 2 && e.y < 2 + (int) items.size() && e.x > x && e.x < x + w - 1)
            {
                if (items[(size_t) (e.y - 2)].name.isEmpty()) continue;
                choose (e.y - 2);
                return;
            }
            if (e.y != 0) return;
            handle (e);
            return;
        }
        // The first letter picks, as in MC.
        if (e.key >= 32 && e.key < 1000)
            for (int i = 0; i < (int) items.size(); ++i)
                if (items[(size_t) i].name.isNotEmpty()
                    && juce::CharacterFunctions::toLowerCase (items[(size_t) i].name[0])
                           == juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) e.key))
                    { choose (i); return; }
    }
}

void Tui::perform (Action a)
{
    auto* p = session.pattern();
    const auto home_ = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    const auto near = session.syxFile() != juce::File() ? session.syxFile().getParentDirectory()
                                                        : juce::File::getCurrentWorkingDirectory();
    juce::ignoreUnused (home_);
    const auto name = juce::String (p != nullptr ? p->name() : "").trim().isEmpty()
                    ? "pattern-" + two (session.number())
                    : juce::File::createLegalFileName (juce::String (p->name()).trim());
    switch (a)
    {
        case actHelp: case actShortcuts: help(); break;
        case actSaveNumber: saveNumber(); break;
        case actLoadNumber: pickNumber(); break;
        case actGroove:     editGroove(); break;
        case actPlay:       session.togglePlay(); break;
        case actStart:      session.play(); break;
        case actStop:       session.stop(); break;
        case actRecord:     session.record (LiveRecorder::Mode::record); break;
        case actOverdub:    session.record (LiveRecorder::Mode::overdub); break;
        case actPage:       view = View::grid; select (track, (step + steps) % (steps * pages)); break;
        case actSamples:    view = view == View::samples ? View::grid : View::samples; break;
        case actPattern:    view = View::grid; break;
        case actPage1: case actPage2: case actPage3: case actPage4:
            view = View::grid;
            select (track, (a - actPage1) * steps + step % steps);
            break;
        case actClearTrack:
            session.aboutToEdit(); p->clearTrack (track); session.edited();
            session.say (juce::String (dtk::trackLabel (track)) + " is empty. Ctrl+Z brings it back.");
            break;
        case actClearStep:
            session.aboutToEdit();
            p->setNote (track, step, std::nullopt);
            p->setVelocity (track, step, std::nullopt);
            p->setStepLength (track, step, std::nullopt);
            p->setSampleLock (track, step, std::nullopt);
            session.edited();
            break;
        case actMenu:       openMenu (0); break;
        case actQuit:       if (confirmQuit()) quitting = true; break;
        case actNew:        if (confirmDiscard()) session.newPattern(); break;
        case actOpen:
            if (confirmDiscard())
                if (const auto f = chooseFile ("Open a pattern", near, "*.syx;*.json"); f != juce::File())
                    session.open (f);
            break;
        case actSaveSyx:
            if (session.syxFile() != juce::File()) { session.saveSyx (session.syxFile()); break; }
            [[fallthrough]];
        case actSaveSyxAs:
            if (const auto f = chooseFile ("Save the .syx", near, "*.syx", name + ".syx"); f != juce::File())
                session.saveSyx (f);
            break;
        case actImportMidi:
            if (const auto f = chooseFile ("Import MIDI", near, "*.mid;*.midi"); f != juce::File())
                if (const auto summary = session.importMidi (f); summary.isNotEmpty())
                    message ("MIDI import", summary);
            break;
        case actExportMidi: exportMidi(); break;
        case actExportWav:  exportWav(); break;
        case actSettings:   editSettings(); break;
        case actUndo:       session.undo(); break;
        case actRedo:       session.redo(); break;
        case actLength:     editLength(); break;
        case actTrackLength: editTrackLength(); break;
        case actTempo:
        {
            std::vector<Item> i { { Item::number, "Tempo", juce::String (session.tempo(), 1), {}, 0, 30, 300, 0.5, 10 } };
            if (form ("Tempo", i)) session.setTempo (i[0].value.getDoubleValue());
            break;
        }
        case actName:
        {
            std::vector<Item> i { { Item::text, "Name", juce::String (p->name()).trim(), {}, 0, 0, 0, 0, 20 } };
            if (form ("Pattern name", i))
                { session.aboutToEdit(); p->setName (i[0].value.toUpperCase().toStdString()); session.edited(); }
            break;
        }
        case actLoop:
            session.engine.setLooping (! session.engine.isLooping());
            session.say (session.engine.isLooping() ? "Loop on." : "Loop off - plays once and stops.");
            break;
        case actLink:          session.setLink (! session.link.enabled()); break;
        case actLinkTransport: session.setLinkStartStop (! session.link.startStopSync()); break;
        case actDownload:   download(); break;
        case actReceive:    if (session.receiving()) session.stopReceiving();
                            else if (confirmDiscard()) session.startReceiving();
                            break;
        case actSend:       send(); break;
        case actDrive:      session.setDriveDigitakt (! session.engine.remoteConfig().enabled); break;
        case actMidiOut:    session.setMidiTracksOut (! session.engine.remoteConfig().sendMidiTracks); break;
        case actEmulator:   openEmulator(); break;
        case actEmulatorOff: letGo(); if (view == View::emulator) view = View::grid; session.switchEmulatorOff(); break;
        case actEmulatorSetup: setUpEmulator(); break;
        case actRefresh:    term::close(); term::open(); break;
        case actLog:        message ("Log file", dtklog::file().getFullPathName()); break;
        case actAbout:
            message ("Digitakt Pattern Editor", "Version " DTK_VERSION ", for the terminal.\n\n"
                     "A pattern editor and sample sequencer for the Elektron Digitakt, grown out of a "
                     "port of elk-herd. Looks borrowed from Midnight Commander.\n\n"
                     "Not made or endorsed by Elektron.");
            break;
        case actNone: break;
    }
}

//== dialogs ===================================================================
bool Tui::confirmDiscard()
{
    return ! session.currentUnsaved()
        || ask ("Discard changes?", "This pattern has unsaved changes. Replacing it loses them.",
                { "Discard", "Cancel" }) == 0;
}

bool Tui::confirmQuit()
{
    const auto numbers = session.unsavedNumbers();
    return numbers.isEmpty()
        || ask ("Quit without saving?", "These patterns have unsaved changes: "
                + numbers.joinIntoString (", "), { "Quit", "Cancel" }) == 0;
}

void Tui::saveNumber()
{
    if (session.wouldReplaceAnother()
        && ask ("Replace pattern " + two (session.number()) + "?",
                "A different pattern is saved under this number.", { "Replace", "Cancel" }) != 0)
        return;
    session.saveNumber();
}

void Tui::pickNumber()
{
    // The names come out of the files, so they are read once, not per redraw.
    juce::StringArray rows;
    for (int n = 1; n <= 99; ++n)
    {
        const auto info = session.info (n);
        juce::String name;
        if (n == session.number()) name = juce::String (session.pattern()->name()).trim();
        else if (info.stored)
            name = juce::JSON::parse (Session::fileFor (n)).getProperty ("name", "").toString().trim();
        rows.add (two (n) + "  " + (name.isNotEmpty() ? name : info.stored ? "(no name)" : info.unsaved ? "(not saved)" : "-")
                      .paddedRight (' ', 20) + (info.unsaved ? " *" : "  "));
    }
    const int pick = list ("Patterns", 99, session.number() - 1, [&] (int i) { return rows[i]; },
                           "* has unsaved changes");
    if (pick >= 0) session.selectNumber (pick + 1);
}

void Tui::editLength()
{
    std::vector<Item> i { { Item::number, "Steps", juce::String (session.pattern()->length()), {}, 0, 1, 128, 1, 8 } };
    if (! form ("Pattern length", i, "1 to 128. More than 64 goes to the Digitakt as two patterns.")) return;
    session.aboutToEdit();
    session.pattern()->setLength (juce::jlimit (1, 128, i[0].value.getIntValue()));
    session.edited();
}

void Tui::editTrackLength()
{
    auto& t = session.groove().tracks[(size_t) track];
    const int pattern = session.pattern()->length();
    std::vector<Item> i { { Item::number, "Steps", juce::String (session.groove().trackLength (track, pattern)),
                            {}, 0, 1, 128, 1, 8 } };
    if (! form ("Length of " + juce::String (dtk::trackLabel (track)), i,
                "The pattern's own length (" + juce::String (pattern) + ") makes the track follow it.")) return;
    const int n = juce::jlimit (1, 128, i[0].value.getIntValue());
    session.aboutToEdit();
    t.length = n == pattern ? 0 : n;
    session.edited();
}

void Tui::editGroove()
{
    auto& g = session.groove();
    auto& t = g.tracks[(size_t) track];
    const auto label = juce::String (dtk::trackLabel (track));
    std::vector<Item> i {
        { Item::number, "Pattern swing %", juce::String (g.swing, 1), {}, 0, 50, 75, 0.5, 10 },
        { Item::toggle, label + " has its own swing", {}, {}, t.swingOverride.has_value() ? 1 : 0 },
        { Item::number, label + " swing %", juce::String (t.swingOverride.value_or (g.swing), 1), {}, 0, 50, 75, 0.5, 10 },
        { Item::number, label + " shift, ms", juce::String (t.timingShiftMs, 1), {}, 0, 0, 60, 0.5, 10 },
        { Item::choice, label + " cut group", {}, { "Off", "Own", "Group 1", "Group 2", "Group 3", "Group 4" },
          (int) t.cutGroup } };
    if (! form ("Groove", i, "50 % is straight. The settings below the first line are for the selected track.")) return;
    session.aboutToEdit();
    g.swing = dtk::Groove::clampSwing (i[0].value.getDoubleValue());
    if (i[1].index != 0) t.swingOverride = dtk::Groove::clampSwing (i[2].value.getDoubleValue());
    else                 t.swingOverride.reset();
    t.timingShiftMs = dtk::Groove::clampShift (i[3].value.getDoubleValue());
    t.cutGroup = (dtk::CutGroup) i[4].index;
    session.edited();
}

void Tui::editSettings()
{
    auto& dm = session.devices;
    juce::StringArray names, rates, buffers, ports { "(none)" }, inPorts { "(none)" };
    if (auto* type = dm.getCurrentDeviceTypeObject()) names = type->getDeviceNames (false);
    const auto setup = dm.getAudioDeviceSetup();
    auto* device = dm.getCurrentAudioDevice();
    if (device != nullptr)
    {
        for (const auto r : device->getAvailableSampleRates()) rates.add (juce::String (juce::roundToInt (r)));
        for (const auto b : device->getAvailableBufferSizes()) buffers.add (juce::String (b));
    }
    if (names.isEmpty())   names.add ("(no audio device)");
    if (rates.isEmpty())   rates.add ("48000");
    if (buffers.isEmpty()) buffers.add ("512");
    for (const auto& o : session.outputs) ports.add (o.name);
    for (const auto& o : session.inputs)  inPorts.add (o.name);

    juce::StringArray exportRates, depths { "16 bit", "24 bit", "32 bit float" };
    for (const int r : SoundSettings::exportRates) exportRates.add (juce::String (r));
    const double db = juce::Decibels::gainToDecibels (session.engine.getGain(), -60.0f);
    const int depth = session.sound.wavBits == 16 ? 0 : session.sound.wavBits == 24 ? 1 : 2;

    std::vector<Item> i {
        { Item::choice, "Audio output", {}, names, juce::jmax (0, names.indexOf (setup.outputDeviceName)) },
        { Item::choice, "Sample rate", {}, rates, juce::jmax (0, rates.indexOf (juce::String (juce::roundToInt (setup.sampleRate)))) },
        { Item::choice, "Buffer", {}, buffers, juce::jmax (0, buffers.indexOf (juce::String (setup.bufferSize))) },
        { Item::number, "Turned down by, dB", juce::String (juce::jmax (0.0, -db), 1), {}, 0, 0, 60, 0.5, 10 },
        { Item::choice, "MIDI output", {}, ports, session.outputIndex + 1 },
        { Item::choice, "MIDI input", {}, inPorts, session.inputIndex + 1 },
        { Item::choice, "Export sample rate", {}, exportRates, juce::jmax (0, exportRates.indexOf (juce::String (session.sound.exportRate))) },
        { Item::choice, "Export bit depth", {}, depths, depth } };
    if (! form ("Settings", i, "Now: " + session.audioDescription())) return;

    const auto rate = rates[i[1].index].getDoubleValue();
    const int buffer = buffers[i[2].index].getIntValue();
    if (names[i[0].index] != setup.outputDeviceName || ! juce::exactlyEqual (rate, setup.sampleRate) || buffer != setup.bufferSize)
        if (const auto problem = session.setAudio (names[i[0].index], rate, buffer); problem.isNotEmpty())
            message ("Audio", problem, true);

    session.engine.setGain (juce::Decibels::decibelsToGain ((float) -juce::jlimit (0.0, 60.0, i[3].value.getDoubleValue()), -60.0f));
    // Choosing the emulated Digitakt as output chooses the input as well.
    const bool newInput = i[5].index - 1 != session.inputIndex;
    if (i[4].index - 1 != session.outputIndex) session.openOutput (i[4].index - 1);
    if (newInput) session.openInput (i[5].index - 1);
    session.sound.exportRate = exportRates[i[6].index].getIntValue();
    session.sound.wavBits = SoundSettings::bitDepths[i[7].index];
    session.saveSettings();
    if (! session.statusIsError) session.say ("Settings saved. Audio: " + session.audioDescription());
}

void Tui::exportMidi()
{
    std::vector<Item> i {
        { Item::number, "Repetitions", juce::String (session.defaultRepetitions()), {}, 0, 1, 128, 1, 8 },
        { Item::choice, "Timing", {}, { "with the groove", "straight" }, 0 },
        { Item::choice, "Chance", {}, { "roll once", "write every trig" }, 0 },
        { Item::choice, "Tracks", {}, { "T1-T8", "T1-T8 and M1-M8", "M1-M8" }, 0 } };
    if (! form ("Export MIDI", i, {}, "Next")) return;
    dtk::gmidi::Options o;
    o.repetitions = juce::jlimit (1, 128, i[0].value.getIntValue());
    o.bakeGroove = i[1].index == 0;
    o.resolveProbability = i[2].index == 0;
    o.includeAudioTracks = i[3].index != 2;
    o.includeMidiTracks = i[3].index != 0;
    draw();
    if (const auto f = chooseFile ("Export MIDI", juce::File::getCurrentWorkingDirectory(), "*.mid",
                                   "pattern-" + two (session.number()) + ".mid"); f != juce::File())
        session.exportMidi (f, o);
}

void Tui::exportWav()
{
    std::vector<Item> i {
        { Item::number, "Repetitions", juce::String (session.defaultRepetitions()), {}, 0, 1, 64, 1, 8 },
        { Item::choice, "End", {}, { "let it ring out", "make a seamless loop" }, 0 } };
    if (! form ("Export WAV", i, {}, "Next")) return;
    draw();
    if (const auto f = chooseFile ("Export WAV", juce::File::getCurrentWorkingDirectory(), "*.wav",
                                   "pattern-" + two (session.number()) + ".wav"); f != juce::File())
        session.exportWav (f, i[1].index == 1, i[0].value.getIntValue());
}

void Tui::download()
{
    if (session.downloading()) { session.cancelDownload(); session.say ("Download stopped."); return; }
    if (session.outputIndex < 0 || session.inputIndex < 0)
        { session.say ("Choose a MIDI output and input first: File > Settings.", true); return; }
    std::vector<Item> i {
        { Item::choice, "Download", {}, { "one pattern", "the whole project" }, 0 },
        { Item::number, "Pattern", "1", {}, 0, 1, 128, 1, 8 } };
    if (! form ("Download from the Digitakt", i, "There is nothing to press on the Digitakt.", "Download")) return;
    if (! confirmDiscard()) return;
    if (i[0].index == 1) session.requestProject();
    else session.requestPattern (juce::jlimit (1, 128, i[1].value.getIntValue()) - 1);
}

void Tui::send()
{
    auto* d = session.dump();
    if (d == nullptr) return;
    if (session.outputIndex < 0) { session.say ("Choose a MIDI output first: File > Settings.", true); return; }
    if (session.emulatorOn())
    {
        if (ask ("Send to the emulated Digitakt", "The pattern goes into slot " + emulatorSend::slotName (d->index)
                 + " of the project that is open there, with the samples it uses. What is in that slot is overwritten.", { "Send", "Cancel" }) == 0)
            session.send (false);
        return;
    }
    const bool isLong = session.pattern()->patternKit().isLong();
    if (ask (isLong ? "Send steps 1-64" : "Send to the Digitakt",
             "On the Digitakt: SETTINGS > SYSEX DUMP > SYSEX RECEIVE > PATTERN, choose the slot, and "
             "wait for WAITING DATA.\n\nThe pattern in that slot is overwritten.", { "Send", "Cancel" }) != 0)
        return;
    if (! session.send (false) || ! isLong) return;
    draw();
    if (ask ("Now steps 65-128", "When the first part has been written: SYSEX RECEIVE > PATTERN again, "
             "with the NEXT slot. That one is overwritten too.", { "Send", "Skip" }) == 0)
        session.send (true);
}

void Tui::help()
{
    message ("Keys",
        " Arrows     move              Space   trig on / off\n"
        " PgUp PgDn  page              Tab     T tracks <-> M tracks\n"
        " n N        note              v V     velocity\n"
        " l L        length            p P     chance, 5 %\n"
        " s S        step's sample     d       back to the track's\n"
        " t T        track's sample    < >     track's own length\n"
        " c          clear step        C F8    clear track\n"
        " #          pattern length    + -     tempo\n"
        " [ ]        pattern 01-99     F3      list of patterns\n"
        "\n"
        " F2 Ctrl+B  save pattern      Ctrl+S  save .syx\n"
        " Ctrl+O     open              Ctrl+N  new\n"
        " Ctrl+Z Y   undo, redo        Ctrl+G  groove\n"
        " F5         play / stop       Ctrl+L  loop\n"
        " r          record notes      o       overdub: add notes\n"
        " 1-8        play T1-T8\n"
        " Ctrl+K     Ableton Link      F7      samples\n"
        " Ctrl+E     export MIDI       Ctrl+W  export WAV\n"
        " Ctrl+D     download          Ctrl+U  send\n"
        " Ctrl+R     receive           F10 Ctrl+Q  quit\n"
        "\n"
        "Small letters go down, capitals up. If the terminal keeps F1 or F10 for itself, press "
        "Esc and then the digit (0 for F10).\n"
        "\n"
        "In the grid the shade is the velocity, a digit is the chance in tens, yellow has its own "
        "note, green its own sample.");
}
