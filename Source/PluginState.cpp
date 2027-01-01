/*
    PluginState.cpp - the editor's side of being a plugin: putting everything
    into a DAW's project file and getting it back.

    The .json and .syx files leave things out that a standalone user can load
    again by hand. A project that opens with half its sound missing is broken,
    so this keeps all of it: every pattern touched, the sample slots with their
    shaping, takes that exist nowhere else, the hosted instruments with their
    sounds, the phrase lanes and the chain.
*/

#include "Log.h"
#include "MainComponent.h"

namespace
{
    const juce::Identifier root ("DIGITAKT_EDITOR"), patternId ("PATTERN"), slotId ("SLOT"),
                           instrumentsId ("INSTRUMENTS"), laneId ("LANE"), chainId ("CHAIN");

    juce::var toVar (const dtk::Bytes& b) { return juce::var (b.data(), b.size()); }

    /** Lossless, and about half the size of the raw floats. */
    juce::MemoryBlock encodeAudio (const std::vector<float>& samples)
    {
        juce::MemoryBlock block;
        juce::FlacAudioFormat flac;
        auto stream = std::make_unique<juce::MemoryOutputStream> (block, false);
        std::unique_ptr<juce::AudioFormatWriter> writer (
            flac.createWriterFor (stream.get(), SamplePool::rate, 1, 24, {}, 5));
        if (writer == nullptr) return {};
        stream.release();
        const float* channel = samples.data();
        writer->writeFromFloatArrays (&channel, 1, (int) samples.size());
        writer.reset();                 // flushes into the block
        return block;
    }

    std::vector<float> decodeAudio (const juce::MemoryBlock& block)
    {
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::AudioFormatReader> reader (
            flac.createReaderFor (new juce::MemoryInputStream (block, false), true));
        if (reader == nullptr) return {};
        std::vector<float> samples ((size_t) reader->lengthInSamples);
        float* channel = samples.data();
        reader->read (&channel, 1, 0, (int) samples.size());
        return samples;
    }
}

juce::MemoryBlock MainComponent::saveState()
{
    juce::ValueTree state (root);
    state.setProperty ("version", 1, nullptr);
    state.setProperty ("number", bankNumber, nullptr);
    state.setProperty ("follow", followHost.load(), nullptr);
    state.setProperty ("loop", engine.isLooping(), nullptr);
    state.setProperty ("gain", engine.getGain(), nullptr);
    state.setProperty ("samplesOn", engine.localAudioEnabled(), nullptr);
    state.setProperty ("instrumentsOn", engine.pluginAudioEnabled(), nullptr);

    // Whole documents, in the instrument's own format plus the two sidecars.
    auto addDocument = [&state] (int number, std::vector<dtk::ElkDump>& d, const dtk::Groove& g,
                                 const juce::File& file, bool isDirty, bool isBankDirty, bool fromBank)
    {
        if (d.empty()) return;
        for (auto& dump : d) dump.refreshContent();
        juce::ValueTree t (patternId);
        t.setProperty ("number", number, nullptr);
        t.setProperty ("syx", toVar (dtk::buildSysExFile (d)), nullptr);
        t.setProperty ("steps", juce::String (dtk::writeSecondHalves (d)), nullptr);
        t.setProperty ("groove", juce::String (g.serialise()), nullptr);
        t.setProperty ("file", file.getFullPathName(), nullptr);
        t.setProperty ("dirty", isDirty, nullptr);
        t.setProperty ("bankDirty", isBankDirty, nullptr);
        t.setProperty ("fromBank", fromBank, nullptr);
        state.appendChild (t, nullptr);
    };
    addDocument (bankNumber, dumps, groove, currentFile, dirty, bankDirty, bankMatchesFile);
    for (auto& [n, p] : parked)
        addDocument (n, p.dumps, p.groove, p.currentFile, p.dirty, p.bankDirty, p.fromBank);

    for (int i = SamplePool::firstUsableSlot; i <= SamplePool::lastUsableSlot; ++i)
    {
        const auto& s = pool.slot (i);
        if (s.empty() || s.raw == nullptr) { encodedSlots.erase (i); continue; }

        juce::ValueTree t (slotId);
        t.setProperty ("slot", i, nullptr);
        t.setProperty ("name", s.name, nullptr);
        if (s.source.existsAsFile())
            t.setProperty ("file", s.source.getFullPathName(), nullptr);
        else
        {
            auto& kept = encodedSlots[i];
            if (kept.first != s.raw) kept = { s.raw, encodeAudio (*s.raw) };
            t.setProperty ("audio", juce::var (kept.second), nullptr);
        }
        const auto& e = s.processing.envelope;
        const std::pair<const char*, double> values[] = {
            { "attack", e.attack }, { "decay", e.decay }, { "sustain", e.sustain },
            { "release", e.release }, { "start", e.startPoint }, { "end", e.endPoint },
            { "fadeIn", e.fadeIn }, { "fadeOut", e.fadeOut } };
        for (const auto& [name, value] : values) t.setProperty (name, value, nullptr);
        t.setProperty ("pitch", s.processing.pitchSemitones, nullptr);
        t.setProperty ("reversed", s.processing.reversed, nullptr);
        state.appendChild (t, nullptr);
    }

    juce::ValueTree instruments (instrumentsId);
    instrumentsPanel.saveInstruments (instruments);
    state.appendChild (instruments, nullptr);

    state.setProperty ("phraseBars", phraseSection.bars, nullptr);
    state.setProperty ("exclusive", phraseSection.overlap == dtk::phrase::Overlap::exclusive, nullptr);
    for (const auto& l : phraseSection.lanes)
    {
        juce::ValueTree t (laneId);
        t.setProperty ("slot", l.slot, nullptr);
        t.setProperty ("loopBars", l.loopBars, nullptr);
        t.setProperty ("volume", l.volume, nullptr);
        t.setProperty ("muted", l.muted, nullptr);
        t.setProperty ("soloed", l.soloed, nullptr);
        t.setProperty ("grid", (int) l.grid, nullptr);
        juce::String cells;                     // 0 = off, else the repeats
        for (const auto& c : l.cells) cells << (c.active ? c.repeats : 0);
        t.setProperty ("cells", cells, nullptr);
        state.appendChild (t, nullptr);
    }

    juce::ValueTree chainTree (chainId);
    chainTree.setProperty ("on", chain.enabled, nullptr);
    juce::StringArray entries;
    for (const auto& e : chain.entries)
        entries.add (juce::String (e.patternIndex) + "x" + juce::String (e.repeats));
    chainTree.setProperty ("entries", entries.joinIntoString (" "), nullptr);
    state.appendChild (chainTree, nullptr);

    juce::MemoryOutputStream out;
    state.writeToStream (out);
    return out.getMemoryBlock();
}

void MainComponent::restoreState (const void* data, size_t size)
{
    const auto state = juce::ValueTree::readFromData (data, size);
    if (! state.hasType (root))
    {
        setStatus ("The project holds nothing this version can read.", true);
        return;
    }
    const juce::ScopedValueSetter<bool> quiet (restoring, true);
    juce::StringArray problems;

    followHost.store (state.getProperty ("follow", true));
    engine.setLooping (state.getProperty ("loop", true));
    engine.setGain ((float) (double) state.getProperty ("gain", SoundSettings::defaultGain));
    sound.gain = engine.getGain();
    engine.setLocalAudioEnabled (state.getProperty ("samplesOn", true));
    engine.setPluginAudioEnabled (state.getProperty ("instrumentsOn", true));
    showAudioSwitches();

    pool.clearAll();
    encodedSlots.clear();
    for (const auto& t : state)
    {
        if (! t.hasType (slotId)) continue;
        const int slot = t["slot"];
        if (! SamplePool::isUsableSlot (slot)) continue;
        const auto name = t["name"].toString();

        if (auto* audio = t["audio"].getBinaryData())
            pool.setSlot (slot, decodeAudio (*audio), name);
        else
        {
            juce::String error;
            const auto path = t["file"].toString();
            if (! juce::File::isAbsolutePath (path)
                || ! pool.loadFromFile (slot, juce::File (path), error))
            {
                problems.add ("sample " + juce::String (slot) + " (" + path + ") is missing");
                continue;
            }
        }
        dtk::SlotProcessing p;
        p.envelope.attack     = t.getProperty ("attack", 0.0);
        p.envelope.decay      = t.getProperty ("decay", 0.0);
        p.envelope.sustain    = t.getProperty ("sustain", 1.0);
        p.envelope.release    = t.getProperty ("release", 0.0);
        p.envelope.startPoint = t.getProperty ("start", 0.0);
        p.envelope.endPoint   = t.getProperty ("end", 1.0);
        p.envelope.fadeIn     = t.getProperty ("fadeIn", 0.0);
        p.envelope.fadeOut    = t.getProperty ("fadeOut", 0.0);
        p.pitchSemitones      = t.getProperty ("pitch", 0);
        p.reversed            = t.getProperty ("reversed", false);
        if (! p.isDefault()) pool.setProcessing (slot, p);
    }

    problems.addArray (instrumentsPanel.loadInstruments (state.getChildWithName (instrumentsId)));

    phraseSection = {};
    phraseSection.bars = state.getProperty ("phraseBars", 1);
    phraseSection.overlap = state.getProperty ("exclusive", false)
        ? dtk::phrase::Overlap::exclusive : dtk::phrase::Overlap::free;
    for (const auto& t : state)
    {
        if (! t.hasType (laneId)) continue;
        dtk::phrase::Lane l;
        l.slot     = t["slot"];
        l.loopBars = juce::jmax (1, (int) t["loopBars"]);
        l.volume   = t["volume"];
        l.muted    = t["muted"];
        l.soloed   = t["soloed"];
        const int g = t["grid"];
        l.grid     = g == 16 ? dtk::phrase::Grid::sixteenth
                   : g == 8  ? dtk::phrase::Grid::eighth : dtk::phrase::Grid::quarter;
        for (const auto c : t["cells"].toString())
        {
            const int repeats = juce::jlimit (0, dtk::phrase::maxRepeats, (int) (c - '0'));
            l.cells.push_back ({ repeats > 0, juce::jmax (1, repeats) });
        }
        phraseSection.lanes.push_back (std::move (l));
    }

    chain.clear();
    const auto chainTree = state.getChildWithName (chainId);
    for (const auto& e : juce::StringArray::fromTokens (chainTree["entries"].toString(), " ", ""))
        if (e.containsChar ('x'))
            chain.add (e.upToFirstOccurrenceOf ("x", false, false).getIntValue(),
                       e.fromFirstOccurrenceOf ("x", false, false).getIntValue());
    chain.enabled = chainTree["on"];

    live.end();
    editor.reset();
    grid.setEditor (nullptr);
    dumps.clear();
    activeDumpIndex = -1;
    parked.clear();
    for (const auto& t : state)
    {
        if (! t.hasType (patternId)) continue;
        const int number = juce::jlimit (1, 99, (int) t["number"]);
        try
        {
            BankEntry entry;
            if (auto* syx = t["syx"].getBinaryData())
            {
                const auto* p = static_cast<const uint8_t*> (syx->getData());
                entry.dumps = dtk::parseSysExFile (dtk::Bytes (p, p + syx->getSize()));
            }
            std::string error;
            dtk::readSecondHalves (t["steps"].toString().toStdString(), entry.dumps, error);
            if (! error.empty()) problems.add (error);
            dtk::Groove::parse (t["groove"].toString().toStdString(), entry.groove);
            const auto path = t["file"].toString();
            if (juce::File::isAbsolutePath (path)) entry.currentFile = juce::File (path);
            entry.dirty     = t["dirty"];
            entry.bankDirty = t["bankDirty"];
            entry.fromBank  = t["fromBank"];
            parked[number]  = std::move (entry);
        }
        catch (const std::exception& e)
        {
            problems.add ("pattern " + juce::String (number) + ": " + e.what());
        }
    }
    openBankPattern (juce::jlimit (1, 99, (int) state.getProperty ("number", 1)));
    poolPanel.refresh();
    recordPanel.refresh();
    arrangePanel.refresh();

    if (! problems.isEmpty()) setStatus ("Restored, but " + problems.joinIntoString ("; ") + ".", true);
}

void MainComponent::hostWindowClosed()
{
    settingsWindow = nullptr;
    instrumentsPanel.closeAllEditors();
    chooser = nullptr;
    juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
}
