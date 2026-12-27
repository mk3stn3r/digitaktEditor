/*  Tests for 128-step patterns.

    A Digitakt I dump holds 64 steps. The promise is that the editor can offer
    twice that without the dump ever noticing, so most of this checks what must
    NOT change, and that nothing past step 64 is quietly dropped.
*/

#include "DigitaktCore.h"
#include "GrooveMidi.h"
#include "PatternRenderer.h"

#include <iostream>

using namespace dtk;

static int failures = 0, checks = 0;
static void check (bool ok, const std::string& what)
{
    ++checks;
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << "\n";
    if (! ok) ++failures;
}

int main()
{
    std::cout << "\n== the dump never notices ==\n";
    {
        auto pk = blankPatternKit (9);
        PatternEditor ed (pk);
        ed.setLength (64);
        ed.setTrig (0, 0, true);
        const auto before = pk.toBytes();

        check (ed.stepCount() == 128, "128 steps can be edited");
        check (! ed.get (0, 100).trig, "a step nobody touched reads as empty");
        check (pk.second.empty(), "and reading it creates nothing");

        ed.setTrig (3, 100, true);
        ed.setNote (3, 100, 72);
        ed.setVelocity (3, 100, 90);
        ed.setSampleLock (3, 100, 17);
        ed.setLength (128);

        check (pk.toBytes() == before, "editing past 64 leaves the dump byte-identical");
        const auto s = ed.get (3, 100);
        check (s.trig && s.note == 72 && s.velocity == 90 && s.sampleLock == 17,
               "a step past 64 keeps trig, note, velocity and sample lock");
        check (! ed.get (3, 36).trig, "and does not leak onto step 100 - 64");
        check (ed.length() == 128 && pk.pattern.length() == 64,
               "the pattern is 128 long while its dump still says 64");
    }

    std::cout << "\n== length ==\n";
    {
        auto pk = blankPatternKit (9);
        PatternEditor ed (pk);
        for (int n : { 1, 16, 63, 64, 65, 96, 127, 128 })
        {
            ed.setLength (n);
            check (ed.length() == n, "length " + std::to_string (n) + " reads back");
        }
        ed.setLength (500);
        check (ed.length() == 128, "and it stops at 128");

        ed.setTrig (0, 90, true);
        ed.setLength (32);
        check (ed.length() == 32 && ! pk.isLong(), "shortening takes effect");
        ed.setLength (128);
        check (ed.get (0, 90).trig, "and lengthening again brings the steps back");

        ed.setTrig (0, 5, true);
        ed.clearTrack (0);
        check (! ed.get (0, 5).trig && ! ed.get (0, 90).trig, "clearing a track clears both halves");
    }

    std::cout << "\n== what goes to the second slot ==\n";
    {
        auto pk = blankPatternKit (9);
        PatternEditor ed (pk);
        ed.setLength (96);
        ed.setTrig (0, 10, true);
        ed.setTrig (1, 70, true);
        ed.setTempo (133.0);
        ed.setSampleSlot (1, 42);
        ed.setName ("LONG");

        const auto half = pk.secondHalfForDevice();
        const auto dump = makePatternKitDump (half, 1);
        const auto back = parseSysExFile (buildSysExFile ({ dump }));
        check (back.size() == 1 && back[0].patternKit.has_value(), "it is a valid dump by itself");
        const auto& h = *back[0].patternKit;
        check (h.toBytes().size() == pk.toBytes().size(), "the size of any other pattern");
        check (h.pattern.tracks[1].trig (6), "step 71 arrives as step 7");
        check (! h.pattern.tracks[0].trig (10), "without any of steps 1-64");
        check (h.pattern.length() == 32, "96 steps leave 32 for the second slot");
        check (h.pattern.tempo() == 133.0 && h.kit.sounds[1].sampleSlot == 42 && h.name() == "LONG",
               "with the same tempo, sounds and name, even when changed afterwards");
    }

    std::cout << "\n== the sidecar ==\n";
    {
        auto a = blankPatternKit (9), b = blankPatternKit (9);
        PatternEditor eb (b);
        eb.setLength (128);
        eb.setTrig (7, 127, true);
        std::vector<ElkDump> dumps { makePatternKitDump (a, 0), makePatternKitDump (b, 5) };

        const auto text = writeSecondHalves (dumps);
        auto loaded = parseSysExFile (buildSysExFile (dumps));
        std::string error;
        check (readSecondHalves (text, loaded, error) == 1 && error.empty(), "one long pattern of two is restored");
        check (loaded[1].patternKit->totalLength() == 128 && loaded[1].patternKit->trigAt (7, 127),
               "with its length and its last step");
        check (loaded[0].patternKit->second.empty(), "and the short one is untouched");

        auto other = parseSysExFile (buildSysExFile ({ makePatternKitDump (a, 0) }));
        error.clear();
        check (readSecondHalves (text, other, error) == 0 && ! error.empty(),
               "a sidecar from another file is refused and reported");

        auto cut = parseSysExFile (buildSysExFile (dumps));
        error.clear();
        check (readSecondHalves (text.substr (0, text.size() / 2), cut, error) == 0 && ! error.empty(),
               "a truncated one is reported, not half-loaded");
        check (cut[1].patternKit->second.empty(), "and leaves the pattern as it was");

        check (writeSecondHalves ({ makePatternKitDump (a, 0) }).empty(),
               "a file with no long pattern needs no sidecar");
    }

    std::cout << "\n== exports reach step 128 ==\n";
    {
        auto pk = blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (128);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setTrig (0, 127, true);
        ed.setNote (0, 127, 67);

        gmidi::Options mo;
        const auto midi = gmidi::renderToMidi (pk, Groove {}, mo);
        check (midi.events.size() == 2 && midi.events[1].startTick == 127 * 240
               && midi.events[1].note == 67, "the MIDI export has step 128, note and all");
        check (midi.totalTicks == 128 * 240, "and is eight bars long");

        std::vector<float> click (64, 0.5f);
        RenderOptions ro;
        ro.sampleRate = 48000.0;
        const auto wav = renderPattern (pk, Groove {}, nullptr,
            [&] (int slot) { return slot == 5 ? &click : nullptr; }, ro);
        check (wav.trigsPlaced == 2, "the WAV export plays both hits");
        check (wav.samples.size() > 762010 && wav.samples[762010] > 0.1f,
               "the last one at 15.875 s, where step 128 is");
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
