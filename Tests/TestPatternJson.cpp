/*  Tests for the JSON pattern files: what goes in must come back, an edit made
    in a text editor must take effect, and a bad file must be refused. */

#include "PatternJson.h"

#include <iostream>

static int failures = 0, checks = 0;
static void check (bool ok, const juce::String& what)
{
    ++checks;
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << "\n";
    if (! ok) ++failures;
}

int main()
{
    using namespace dtk;

    auto pk = blankPatternKit (9);
    PatternEditor ed (pk);
    ed.setName ("TEST \"1\"");
    ed.setTempo (133.5);
    ed.setLength (96);
    ed.setSampleSlot (0, 5);
    ed.setTrig (0, 0, true);
    ed.setTrig (0, 4, true);
    ed.setNote (0, 4, 67);
    ed.setVelocity (0, 4, 90);
    ed.setStepLength (0, 4, 3);
    ed.setSampleLock (0, 4, 17);
    ed.setSoundPoolLock (0, 4, 9);
    ed.setNote (0, 8, 60);              // a lock equal to the track's default
    ed.setTrig (9, 79, true);           // M2, step 80
    ed.setTrig (1, 120, true);          // past the end of the pattern

    Groove g;
    g.swing = 58.5;
    g.restart = 96;
    g.perTrack = true;
    g.tracks[0].setProbability (4, 0.35);
    g.tracks[0].cutGroup = CutGroup::group2;
    g.tracks[9].swingOverride = 62.0;
    g.tracks[9].timingShiftMs = 12.5;
    g.tracks[2].length = 12;

    patternjson::Context c;
    c.number = 7;
    c.slot = 6;
    c.sample = [] (int s) -> patternjson::SampleRef
        { return s == 17 ? patternjson::SampleRef { "snare", "/tmp/snare.wav" }
                         : patternjson::SampleRef { "kick", "" }; };
    c.instrument = [] (int i) { return i == 1 ? juce::String ("Pivot") : juce::String(); };

    const auto text = patternjson::write (pk, g, c);

    std::cout << "\n== what is written ==\n";
    juce::var root;
    check (juce::JSON::parse (text, root).wasOk(), "it is valid JSON");
    const auto step = root["tracks"][0]["steps"][4];
    check ((int) step["step"] == 5 && (bool) step["trig"] && (int) step["note"] == 67
           && (int) step["velocity"] == 90 && (int) step["length"] == 3
           && (double) step["probability"] == 35.0 && (int) step["sample"] == 17
           && step["sampleName"].toString() == "snare" && (int) step["soundPool"] == 9,
           "a step carries note, velocity, length, probability, sample and sound pool");
    const auto plain = root["tracks"][0]["steps"][0];
    check ((int) plain["note"] == 60 && (int) plain["velocity"] == 100
           && (int) plain["sample"] == 5 && plain["locks"].size() == 0,
           "an unlocked step shows the values that sound, with no locks");
    check (root["tracks"][9]["steps"][79]["instrument"].toString() == "Pivot",
           "a MIDI step names its instrument");
    check (root["tracks"][0]["steps"].size() == 96, "every step of the pattern is there");
    check (root["tracks"][1]["steps"].size() == 121, "and one set past the end is not lost");

    check ((int) root["tracks"][2]["length"] == 12 && root["tracks"][0]["length"].isVoid(),
           "a track's own length is written, and null where it follows the pattern");

    std::cout << "\n== round trip ==\n";
    const auto back = patternjson::read (text);
    check (back.kit.has_value() && back.error.isEmpty() && back.notes.isEmpty(), "it loads " + back.error);
    check (back.kit->toBytes() == pk.toBytes(), "with steps 1-64 byte-identical");
    check (back.kit->second.front().toBytes() == pk.second.front().toBytes(), "and steps 65-128 too");
    check (back.kit->totalLength() == 96 && back.slot == 6, "and the same length and slot");
    check (back.groove.serialise() == g.serialise(), "swing, shift, chance and cut groups return");
    check (back.samples.at (17).file == "/tmp/snare.wav" && back.samples.at (5).name == "kick"
           && back.instruments[1] == "Pivot", "samples and instruments are listed");

    std::cout << "\n== edited by hand ==\n";
    auto edited = text.replaceFirstOccurrenceOf ("\"step\": 1, \"trig\": true, \"note\": 60",
                                                 "\"step\": 1, \"trig\": true, \"note\": 72")
                      .replaceFirstOccurrenceOf ("\"length\": 96", "\"length\": 32");
    const auto e = patternjson::read (edited);
    check (e.kit->lockAt (0, "note", 0) == 72, "a changed note takes effect without touching locks");
    check (e.kit->totalLength() == 32, "and so does a changed length");

    auto wild = text.replace ("\"velocity\": 90", "\"velocity\": 900")
                    .replace ("\"probability\": 35.0", "\"probability\": -4");
    const auto w = patternjson::read (wild);
    check (w.kit->lockAt (0, "velocity", 4) == 127 && w.groove.tracks[0].probabilityAt (4) == 0.0,
           "values out of range are brought into it");

    const auto cut = text.fromFirstOccurrenceOf ("\"device\": {", true, false);
    const auto bare = patternjson::read (text.replace (cut, "}\n}"));
    check (bare.kit.has_value() && bare.notes.size() == 1 && bare.kit->trigAt (0, 4)
           && bare.kit->lockAt (0, "note", 4) == 67 && bare.kit->trigAt (9, 79),
           "without device data the steps still load, and it says so");

    std::cout << "\n== refused ==\n";
    for (const auto& bad : { juce::String(), juce::String ("hello"), text.substring (0, text.length() / 2),
                             juce::String ("{\"format\":\"other\"}"), juce::String ("[1,2]"),
                             text.replace ("\"version\": 1", "\"version\": 2"),
                             text.replace ("\"patternData\": \"", "\"patternData\": \"AAAA!") })
    {
        const auto r = patternjson::read (bad);
        check (! r.kit.has_value() && r.error.isNotEmpty(), "refused: " + r.error);
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
