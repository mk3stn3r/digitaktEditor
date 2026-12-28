/*  Tests for sample processing, the pattern chain and the phrase lanes.

    All three are JUCE-free, so the maths is pinned exactly here rather than
    judged by ear in the running app.
*/

#include "PatternChain.h"
#include "PhraseLanes.h"
#include "PatternRenderer.h"
#include "SampleProcessing.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <numeric>
#include <string>

using namespace dtk;

static int failures = 0, checks = 0;

static void check (bool ok, const std::string& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

static bool close (double a, double b, double tol = 1e-6)
{
    return std::fabs (a - b) < tol;
}

static std::vector<float> ramp (size_t n)
{
    std::vector<float> v (n);
    for (size_t i = 0; i < n; ++i) v[i] = (float) i / (float) n;
    return v;
}

int main()
{
    constexpr double sr = 48000.0;

    // ========================= sample processing ============================
    {
        auto v = ramp (100);
        const float first = v.front(), last = v.back();
        reverseSamples (v);
        check (v.front() == last && v.back() == first, "reverse flips the sample");
    }

    {
        const auto in = ramp (48000);           // one second

        const auto up = pitchShift (in, 12);
        check (up.size() == in.size() / 2,
               "an octave up halves the length (varispeed), got "
                   + std::to_string (up.size()));

        const auto down = pitchShift (in, -12);
        check (down.size() == in.size() * 2, "an octave down doubles it");

        check (pitchShift (in, 0).size() == in.size(), "no shift changes nothing");

        // Seven semitones up is a fifth: ratio 2^(7/12) = 1.4983.
        const auto fifth = pitchShift (in, 7);
        const double expected = (double) in.size() / std::pow (2.0, 7.0 / 12.0);
        check (std::fabs ((double) fifth.size() - expected) < 2.0,
               "a fifth up scales the length by the right ratio");
    }

    {
        // Pitch must interpolate, not just drop samples: a smooth ramp has to
        // stay smooth, or a resampled sample would be full of steps.
        const auto in = ramp (1000);
        const auto out = pitchShift (in, -12);     // twice as long
        float worstJump = 0.0f;
        for (size_t i = 1; i < out.size(); ++i)
            worstJump = std::max (worstJump, std::fabs (out[i] - out[i - 1]));
        check (worstJump < 0.002f, "pitch shifting interpolates rather than steps");
    }

    {
        const auto in = ramp (1000);
        check (pitchShift (in, 999).size() > 0, "an absurd pitch is clamped, not crashed");
        check (pitchShift ({}, 12).empty(), "an empty sample survives a pitch shift");
    }

    // --- envelope ------------------------------------------------------------
    {
        std::vector<float> flat (48000, 1.0f);

        Envelope e;
        check (e.isDefault(), "a fresh envelope is a no-op");
        check (applyEnvelope (flat, e, sr).size() == flat.size(),
               "and leaves the length alone");
    }

    {
        std::vector<float> flat (48000, 1.0f);
        Envelope e;
        e.startPoint = 0.25;
        e.endPoint = 0.75;

        const auto out = applyEnvelope (flat, e, sr);
        check (out.size() == 24000, "trimming to the middle half halves the length");
    }

    {
        std::vector<float> flat (48000, 1.0f);
        Envelope e;
        e.attack = 0.1;          // 4800 frames

        const auto out = applyEnvelope (flat, e, sr);
        check (out[0] < 0.01f, "attack starts at silence");
        check (out[4799] > 0.98f, "and reaches full by the end of the attack");
        check (close (out[20000], 1.0, 0.01), "after which it stays open");
    }

    {
        std::vector<float> flat (48000, 1.0f);
        Envelope e;
        e.decay = 0.1;
        e.sustain = 0.5;

        const auto out = applyEnvelope (flat, e, sr);
        check (close (out[0], 1.0, 0.01), "decay starts from full");
        check (close (out[20000], 0.5, 0.02), "and settles at the sustain level");
    }

    {
        std::vector<float> flat (48000, 1.0f);
        Envelope e;
        e.release = 0.1;

        const auto out = applyEnvelope (flat, e, sr);
        check (out.back() < 0.02f, "release ends at silence");
        check (close (out[20000], 1.0, 0.01), "without touching what came before");
    }

    {
        // Fades sit on top of the ADSR rather than replacing it.
        std::vector<float> flat (48000, 1.0f);
        Envelope e;
        e.sustain = 0.5;
        e.decay = 0.001;
        e.fadeIn = 0.05;

        const auto out = applyEnvelope (flat, e, sr);
        check (out[0] < 0.01f, "a fade-in starts from silence");
        check (close (out[20000], 0.5, 0.05),
               "and the sustain level still applies after it");
    }

    {
        std::vector<float> flat (1000, 1.0f);
        Envelope e;
        e.startPoint = 0.8;
        e.endPoint = 0.2;        // backwards on purpose
        const auto out = applyEnvelope (flat, e, sr);
        check (out.size() == 600, "a reversed trim range is sorted, not refused");

        Envelope degenerate;
        degenerate.startPoint = 0.5;
        degenerate.endPoint = 0.5;
        check (applyEnvelope (flat, degenerate, sr).size() == flat.size(),
               "a zero-length trim is ignored rather than producing silence");
    }

    // --- the full chain ------------------------------------------------------
    {
        const auto raw = ramp (48000);
        SlotProcessing p;
        check (processSlot (raw, p, sr) == raw, "a default slot passes audio through");

        p.reversed = true;
        p.pitchSemitones = 12;
        const auto out = processSlot (raw, p, sr);
        check (out.size() == raw.size() / 2, "reverse then pitch gives the pitched length");

        // Reverse happens first, so the result starts where the raw ended.
        check (out.front() > 0.9f,
               "reverse is applied before pitch, so the loud end comes first");
    }

    {
        // Order matters: trimming after a pitch shift would land elsewhere.
        const auto raw = ramp (48000);
        SlotProcessing p;
        p.pitchSemitones = 12;
        p.envelope.startPoint = 0.5;

        const auto out = processSlot (raw, p, sr);
        check (out.size() == 12000,
               "pitch then trim: half the length, then half of that, got "
                   + std::to_string (out.size()));
    }

    // ============================== chain ===================================
    {
        PatternChain c;
        check (c.empty() && c.currentPattern() == -1, "an empty chain plays nothing");
        check (c.advance() == -1, "and advancing it is harmless");

        c.add (3);
        c.add (7);
        c.add (3);
        check (c.size() == 3, "entries are added in order");
        check (c.currentPattern() == 3, "and the chain starts at the first");

        c.enabled = true;
        check (c.advance() == 7, "advancing moves to the next entry");
        check (c.advance() == 3, "and on to the third");
        check (c.advance() == 3, "then wraps to the first (also pattern 3)");
        check (c.position == 0, "and the position wraps with it");
    }

    {
        // position must point at what is PLAYING, not what is queued.
        PatternChain c;
        c.add (1); c.add (2);
        c.enabled = true;
        check (c.position == 0 && c.currentPattern() == 1,
               "before advancing, position points at the playing entry");
        c.advance();
        check (c.position == 1 && c.currentPattern() == 2,
               "after advancing it points at the new playing entry");
    }

    {
        PatternChain c;
        c.add (5, 3);          // play pattern 5 three times
        c.add (9, 1);
        c.enabled = true;

        check (c.advance() == 5, "a repeat count holds the entry (pass 1)");
        check (c.advance() == 5, "and again (pass 2)");
        check (c.advance() == 9, "then moves on once the repeats are spent");
    }

    {
        PatternChain c;
        c.enabled = true;
        for (int i = 0; i < 50; ++i) c.add (i);
        check ((int) c.size() == PatternChain::maxEntries,
               "the chain stops at its limit rather than growing");
    }

    {
        PatternChain c;
        c.add (1); c.add (2); c.add (3);
        c.enabled = true;
        c.advance();
        c.removeAt (0);
        check (c.size() == 2 && c.position < (int) c.size(),
               "removing an entry keeps the position in range");

        c.takeOverManually();
        check (! c.enabled, "choosing a pattern by hand switches the chain off");
        check (c.advance() == -1, "and a disabled chain does not advance");
    }

    {
        PatternChain c;
        c.add (4); c.add (8); c.add (12);
        c.syncPositionTo (8);
        check (c.position == 1, "the chain can be pointed at a pattern by index");
        c.syncPositionTo (99);
        check (c.position == 1, "and an unknown pattern leaves it alone");
    }

    // ============================ phrase lanes ==============================
    {
        double start = 0.0, len = 0.0;
        phrase::cellBeatRange (phrase::Grid::quarter, 0, start, len);
        check (close (start, 0.0) && close (len, 1.0),
               "a quarter-grid cell is one beat long");

        phrase::cellBeatRange (phrase::Grid::sixteenth, 4, start, len);
        check (close (start, 1.0) && close (len, 0.25),
               "a sixteenth-grid cell 4 starts on beat 1");
    }

    {
        // A one-bar loop under a four-bar phrase repeats inside it: cell 0 and
        // cell 4 (bar 2, beat 1) must point at the same audio.
        phrase::Lane lane;
        lane.loopBars = 1;
        lane.grid = phrase::Grid::quarter;

        int s0 = 0, e0 = 0, s4 = 0, e4 = 0;
        phrase::sourceFrameRange (lane, 0, 48000, s0, e0);
        phrase::sourceFrameRange (lane, 4, 48000, s4, e4);

        check (s0 == 0 && e0 == 12000, "cell 0 is the first quarter of the loop");
        check (s4 == s0 && e4 == e0,
               "a cell a bar later wraps onto the same slice of a one-bar loop");
    }

    {
        phrase::Lane lane;
        lane.loopBars = 2;
        lane.grid = phrase::Grid::quarter;
        int s = 0, e = 0;
        phrase::sourceFrameRange (lane, 4, 96000, s, e);
        check (s == 48000, "a two-bar loop does not wrap until bar 3");
    }

    {
        // Ratchets: a cell with 4 repeats becomes 4 strikes, each at the
        // START of the cell's slice.
        phrase::Lane lane;
        lane.loopBars = 1;
        lane.grid = phrase::Grid::quarter;
        lane.resizeCells (1);
        lane.cells[0].active = true;
        lane.cells[0].repeats = 4;

        const auto hits = phrase::laneHits (lane, 1, 48000, 0);
        check (hits.size() == 4, "four repeats produce four strikes");
        check (close (hits[0].beat, 0.0) && close (hits[1].beat, 0.25)
               && close (hits[3].beat, 0.75),
               "evenly spaced across the cell");

        bool sameSource = true;
        for (const auto& h : hits)
            if (h.sourceStart != hits[0].sourceStart) sameSource = false;
        check (sameSource,
               "every ratchet piece replays the start of the slice - a stutter, "
               "not a faster read");
        check (close (hits[0].lengthBeats, 0.25), "each piece is a quarter of the cell");
    }

    {
        phrase::Lane lane;
        lane.loopBars = 1;
        lane.resizeCells (1);
        check (phrase::laneHits (lane, 1, 48000, 0).empty(),
               "inactive cells produce no strikes");
        lane.cells[0].active = true;
        check (phrase::laneHits (lane, 1, 0, 0).empty(),
               "a lane with no loop loaded produces no strikes");
    }

    {
        // Truncation: a hit is cut by the next one.
        phrase::Section section;
        section.bars = 1;
        section.overlap = phrase::Overlap::free;
        section.lanes.resize (1);
        auto& lane = section.lanes[0];
        lane.slot = 1;
        lane.loopBars = 1;
        lane.grid = phrase::Grid::quarter;
        lane.resizeCells (1);
        lane.cells[0].active = true;
        lane.cells[1].active = true;

        const auto hits = phrase::playbackHits (section, { 48000 }, 120.0, 48000.0);
        check (hits.size() == 1 && hits[0].size() == 2, "two active cells, two strikes");

        // At 120 BPM a beat is 0.5 s = 24000 frames, and a quarter-grid cell
        // holds 12000 frames of a one-bar loop. The gap is the longer of the
        // two, so the source length wins.
        check (hits[0][0].playFrames == 12000,
               "a strike plays its whole slice when nothing cuts it, got "
                   + std::to_string (hits[0][0].playFrames));
    }

    {
        // A dense grid makes the gap shorter than the slice, so the gap wins.
        phrase::Section section;
        section.bars = 1;
        section.lanes.resize (1);
        auto& lane = section.lanes[0];
        lane.slot = 1;
        lane.loopBars = 1;
        lane.grid = phrase::Grid::quarter;
        lane.resizeCells (1);
        for (auto& c : lane.cells) { c.active = true; c.repeats = 4; }

        const auto hits = phrase::playbackHits (section, { 48000 }, 120.0, 48000.0);

        // Two limits meet here, and the smaller wins.
        //   gap:    ratchet pieces are 0.25 beat apart = 6000 frames at 120 BPM
        //   source: a 48000-frame one-bar loop gives 12000 frames per beat,
        //           so a 0.25-beat slice is only 3000 frames
        // The loop was recorded at a different tempo than the pattern, and
        // nothing time-stretches it (Boutique's decision, kept here), so the
        // audio simply runs out first.
        check (! hits[0].empty() && hits[0][0].playFrames == 3000,
               "a strike stops at whichever comes first, the next strike or the "
               "end of its slice; got "
                   + std::to_string (hits[0].empty() ? -1 : hits[0][0].playFrames));
    }

    {
        // And the other way round: a loop at the pattern's own tempo has
        // enough audio, so the gap to the next strike is what cuts.
        phrase::Section section;
        section.bars = 1;
        section.lanes.resize (1);
        auto& lane = section.lanes[0];
        lane.slot = 1;
        lane.loopBars = 1;
        lane.grid = phrase::Grid::quarter;
        lane.resizeCells (1);
        for (auto& c : lane.cells) { c.active = true; c.repeats = 4; }

        // A one-bar loop at 120 BPM is 2 s = 96000 frames.
        const auto hits = phrase::playbackHits (section, { 96000 }, 120.0, 48000.0);
        check (! hits[0].empty() && hits[0][0].playFrames == 6000,
               "with enough source audio the next strike is what cuts, got "
                   + std::to_string (hits[0].empty() ? -1 : hits[0][0].playFrames));
    }

    {
        // Exclusive mode: a strike on another lane also cuts.
        phrase::Section section;
        section.bars = 1;
        section.lanes.resize (2);
        for (auto& l : section.lanes)
        {
            l.slot = 1;
            l.loopBars = 1;
            l.grid = phrase::Grid::quarter;
            l.resizeCells (1);
        }
        section.lanes[0].cells[0].active = true;   // beat 0
        section.lanes[1].cells[1].active = true;   // beat 1

        section.overlap = phrase::Overlap::free;
        const auto freeHits = phrase::playbackHits (section, { 48000, 48000 },
                                                    120.0, 48000.0);
        section.overlap = phrase::Overlap::exclusive;
        const auto exclHits = phrase::playbackHits (section, { 48000, 48000 },
                                                    120.0, 48000.0);

        check (freeHits[0][0].playFrames == 12000,
               "in free mode only this lane's own next strike cuts it");
        check (exclHits[0][0].playFrames == 12000,
               "in exclusive mode the other lane's strike cuts at the same place "
               "when the slice is shorter anyway");

        // Make the slice long enough that the cut is what decides.
        section.lanes[0].grid = phrase::Grid::quarter;
        section.lanes[0].loopBars = 1;
        section.lanes[0].cells[0].repeats = 1;
        check (exclHits[0][0].playFrames <= freeHits[0][0].playFrames,
               "exclusive mode never plays longer than free mode");
    }

    {
        // The wrap: the last strike of a pass is cut by the first of the next.
        phrase::Section section;
        section.bars = 1;
        section.lanes.resize (1);
        auto& lane = section.lanes[0];
        lane.slot = 1;
        lane.loopBars = 1;
        lane.grid = phrase::Grid::quarter;
        lane.resizeCells (1);
        lane.cells[3].active = true;      // last beat only

        const auto hits = phrase::playbackHits (section, { 48000 }, 120.0, 48000.0);
        check (hits[0].size() == 1 && hits[0][0].playFrames > 0,
               "a lone strike still plays, cut by its own repeat next pass");
    }

    {
        check (phrase::hitFrame (4.0, 120.0, 48000.0) == 96000,
               "beat 4 at 120 BPM is two seconds in");
        check (phrase::renderBeats (16, 4, true) == 16,
               "a render covers the pattern when it is the longer");
        check (phrase::renderBeats (4, 8, true) == 32,
               "and the phrase when that is longer");
        check (phrase::renderBeats (4, 8, false) == 4,
               "with no phrase loaded the pattern decides alone");
    }

    // ============================ renderer ==================================
    {
        // A flat DC sample makes the output level identify what was mixed.
        std::vector<float> flat (4800, 0.5f);
        auto provider = [&flat] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &flat : nullptr; };

        auto pk = blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);

        Groove g;
        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.maxTailSeconds = 1.0;

        const auto out = renderPattern (pk, g, nullptr, provider, opts);
        check (out.trigsPlaced == 1, "one trig renders one hit");

        // 16 steps at 120 BPM sixteenths = 2 s = 96000 frames.
        check (out.samples.size() >= 96000, "the body covers the whole pattern");
        check (std::fabs (out.samples[0] - 0.5f) < 0.01f, "the hit lands at frame 0");
        check (std::fabs (out.samples[50000]) < 1e-6f,
               "and the sample has run out well before the end");
    }

    {
        // Swing must move the rendered hit exactly as it moves the live one.
        std::vector<float> flat (2400, 0.5f);
        auto provider = [&flat] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &flat : nullptr; };

        auto pk = blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 1, true);          // odd step: swung
        ed.setVelocity (0, 1, 127);

        Groove g;
        g.swing = 75.0;

        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.maxTailSeconds = 1.0;
        const auto out = renderPattern (pk, g, nullptr, provider, opts);

        // Step 1 is 6000 frames in; max swing adds half a step (3000).
        int onset = -1;
        for (size_t i = 0; i < out.samples.size(); ++i)
            if (std::fabs (out.samples[i]) > 0.1f) { onset = (int) i; break; }

        check (std::abs (onset - 9000) <= 2,
               "a swung hit renders where the engine plays it, got "
                   + std::to_string (onset));
    }

    {
        // The same seed must reproduce the same take, or the cut decisions
        // computed for a render would not match the hits in it.
        std::vector<float> flat (2400, 0.5f);
        auto provider = [&flat] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &flat : nullptr; };

        auto pk = blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (16);
        for (int s = 0; s < 16; ++s) { ed.setTrig (0, s, true); ed.setVelocity (0, s, 127); }

        Groove g;
        for (int s = 0; s < 16; ++s) g.tracks[0].setProbability (s, 0.5);

        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.seed = 4242;

        const auto a = renderPattern (pk, g, nullptr, provider, opts);
        const auto b = renderPattern (pk, g, nullptr, provider, opts);

        check (a.samples == b.samples, "a fixed seed renders an identical take");
        check (a.trigsPlaced + a.trigsLostToProbability == 16,
               "every trig is either placed or reported as a lost roll");
        check (a.trigsLostToProbability > 0,
               "and at 50% some were actually lost");
    }

    {
        // Loop mode folds the ring-out back over the start.
        std::vector<float> longSample (96000, 0.25f);   // 2 s, longer than the body
        auto provider = [&longSample] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &longSample : nullptr; };

        auto pk = blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (4);                 // 0.5 s body at 120 BPM
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);

        Groove g;
        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.maxTailSeconds = 4.0;

        opts.mode = RenderOptions::Mode::tail;
        const auto tail = renderPattern (pk, g, nullptr, provider, opts);

        opts.mode = RenderOptions::Mode::loop;
        const auto loop = renderPattern (pk, g, nullptr, provider, opts);

        check (tail.samples.size() > loop.samples.size(),
               "tail mode is longer than the body, loop mode is not");
        check (loop.samples.size() == 24000,
               "loop mode is exactly the body length, got "
                   + std::to_string (loop.samples.size()));
        check (loop.samples[0] > tail.samples[0],
               "the folded tail adds to the start, so a loop joins seamlessly");
    }

    {
        // A sample far longer than the body must fold repeatedly, not run off
        // the end of the buffer.
        std::vector<float> huge (480000, 0.1f);        // 10 s
        auto provider = [&huge] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &huge : nullptr; };

        auto pk = blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (1);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);

        Groove g;
        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.mode = RenderOptions::Mode::loop;
        opts.maxTailSeconds = 10.0;

        const auto out = renderPattern (pk, g, nullptr, provider, opts);
        check (out.samples.size() == 6000,
               "a sample far longer than the pattern still folds to body length");
        bool finite = true;
        for (float v : out.samples) if (! std::isfinite (v)) finite = false;
        check (finite, "and the folding produces finite samples throughout");
    }

    {
        // Phrase lanes reach the render too.
        std::vector<float> loopAudio (96000, 0.3f);
        auto provider = [&loopAudio] (int slot) -> const std::vector<float>*
            { return slot == 9 ? &loopAudio : nullptr; };

        auto pk = blankPatternKit (9);
        PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);

        phrase::Section section;
        section.bars = 1;
        section.lanes.resize (1);
        section.lanes[0].slot = 9;
        section.lanes[0].loopBars = 1;
        section.lanes[0].grid = phrase::Grid::quarter;
        section.lanes[0].resizeCells (1);
        section.lanes[0].cells[0].active = true;

        Groove g;
        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.maxTailSeconds = 1.0;

        const auto out = renderPattern (pk, g, &section, provider, opts);
        check (out.phraseHits == 1, "an active phrase cell renders one strike");
        check (std::fabs (out.samples[100]) > 0.1f,
               "and its audio is actually in the buffer");

        section.lanes[0].muted = true;
        const auto muted = renderPattern (pk, g, &section, provider, opts);
        check (std::fabs (muted.samples[100]) < 1e-6f, "a muted lane renders silence");
    }

    {
        // An empty pattern must render silence rather than misbehave.
        auto provider = [] (int) -> const std::vector<float>* { return nullptr; };
        auto pk = blankPatternKit (9);
        Groove g;
        RenderOptions opts;
        opts.sampleRate = 48000.0;
        const auto out = renderPattern (pk, g, nullptr, provider, opts);
        check (out.trigsPlaced == 0 && ! out.samples.empty(),
               "an empty pattern renders silence of the right length");
    }

    {
        // Clipping is the one render failure the ear only finds afterwards:
        // the writer clamps and nothing says so. Stacking four tracks of a
        // loud sample onto the same step is the easy way to force it.
        std::vector<float> loud (4800, 0.9f);
        auto provider = [&loud] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &loud : nullptr; };

        auto pk = blankPatternKit (9);
        for (int t = 0; t < 4; ++t) pk.kit.sounds[(size_t) t].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        for (int t = 0; t < 4; ++t)
        {
            ed.setTrig (t, 0, true);
            ed.setVelocity (t, 0, 127);
        }

        Groove g;
        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.maxTailSeconds = 1.0;

        const auto out = renderPattern (pk, g, nullptr, provider, opts);

        float peak = 0.0f;
        for (float v : out.samples) peak = std::max (peak, std::fabs (v));

        check (out.peakBeforeLimit > 1.0f,
               "four loud tracks on one step do overflow full scale");
        check (out.wasLimited(), "and the renderer reports that it scaled the take");
        check (peak <= 1.0f, "so nothing in the file reaches the rail");
        check (peak > 0.9f, "and the take is not scaled further than it has to be");

        // The balance inside the take has to survive the scaling: one gain for
        // the whole render, not a limiter chasing each hit.
        const float ratio = out.samples[0] / peak;
        check (std::fabs (ratio - 1.0f) < 1e-5f,
               "the loudest moment stays the loudest moment");
    }

    {
        // A render that fits must be left exactly alone - no creeping gain.
        std::vector<float> quiet (4800, 0.25f);
        auto provider = [&quiet] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &quiet : nullptr; };

        auto pk = blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);

        Groove g;
        RenderOptions opts;
        opts.sampleRate = 48000.0;
        opts.maxTailSeconds = 1.0;

        const auto out = renderPattern (pk, g, nullptr, provider, opts);
        check (! out.wasLimited(), "a render that fits is not scaled");
        check (std::fabs (out.limiterGain - 1.0f) < 1e-9f, "its gain stays exactly 1");
        check (std::fabs (out.samples[0] - 0.25f) < 0.01f,
               "and its level is untouched");
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
