#include "PatternJson.h"

#include <set>

namespace patternjson
{
namespace
{
    constexpr const char* formatTag = "digitakt-editor-pattern";
    constexpr int formatVersion = 1;

    juce::String str (const juce::var& v)     { return juce::JSON::toString (v, true); }
    juce::String jsonString (const juce::String& s) { return str (juce::var (s)); }
    juce::String orNull (const juce::String& s) { return s.isEmpty() ? "null" : jsonString (s); }

    int defaultLength (const dtk::Track& t)
        { return t.skip2.size() > 2 ? (int) t.skip2[2] : 14; }

    double percent (double p) { return std::round (p * 10000.0) / 100.0; }

    juce::String base64 (const dtk::Bytes& b)
        { return juce::Base64::toBase64 (b.data(), b.size()); }

    dtk::Bytes fromBase64 (const juce::String& s)
    {
        juce::MemoryOutputStream out;
        if (! juce::Base64::convertFromBase64 (out, s)) return {};
        const auto* p = static_cast<const uint8_t*> (out.getData());
        return dtk::Bytes (p, p + out.getDataSize());
    }

    bool isNumber (const juce::var& v)
        { return v.isInt() || v.isInt64() || v.isDouble(); }

    int intIn (const juce::var& v, int lo, int hi, int fallback)
        { return isNumber (v) ? juce::jlimit (lo, hi, juce::roundToInt ((double) v)) : fallback; }
}

juce::String write (const dtk::PatternKit& source, const dtk::Groove& groove,
                    const Context& context)
{
    // PatternEditor only reads here; the copy keeps the source const.
    auto pk = source;
    const dtk::PatternEditor ed (pk);

    const auto sampleOf = [&] (int slot)
        { return context.sample && slot > 0 ? context.sample (slot) : SampleRef {}; };

    std::set<int> used;
    // Streams: a String looks for its end again on every <<.
    juce::MemoryOutputStream tracks;

    for (int t = 0; t < ed.numTracks(); ++t)
    {
        const auto& track = pk.pattern.tracks[(size_t) t];
        const auto& g = groove.tracks[(size_t) juce::jmin (t, dtk::Groove::maxTracks - 1)];
        const bool audio = ed.isAudioTrack (t);
        const int trackSlot = audio ? ed.sampleSlot (t) : 0;
        const auto instrument = ! audio && t >= 8 && t < 16 && context.instrument
                              ? context.instrument (t - 8) : juce::String();

        // Write as far as the pattern plays, or further if there is something
        // stored beyond its end.
        int last = groove.trackLength (t, ed.length());
        for (int s = last; s < ed.stepCount(); ++s)
        {
            const auto st = ed.get (t, s);
            if (st.trig || st.note || st.velocity || st.length || st.sampleLock
                || st.sampleSlot || g.probabilityAt (s) < 1.0)
                last = s + 1;
        }

        if (trackSlot > 0) used.insert (trackSlot);

        juce::MemoryOutputStream steps;
        for (int s = 0; s < last; ++s)
        {
            const auto st = ed.get (t, s);

            steps << (s ? ",\n" : "") << "        { \"step\": " << (s + 1)
                  << ", \"trig\": " << (st.trig ? "true" : "false")
                  << ", \"note\": " << st.note.value_or (track.defaultNote())
                  << ", \"velocity\": " << st.velocity.value_or (track.defaultVelocity())
                  << ", \"length\": " << st.length.value_or (defaultLength (track))
                  << ", \"probability\": " << str (percent (g.probabilityAt (s)));

            if (audio)
            {
                const int slot = st.sampleLock.value_or (trackSlot);
                if (st.sampleLock) used.insert (slot);
                steps << ", \"sample\": " << slot
                      << ", \"sampleName\": " << orNull (sampleOf (slot).name);
            }
            else
                steps << ", \"instrument\": " << orNull (instrument);

            steps << ", \"soundPool\": " << (st.sampleSlot ? juce::String (*st.sampleSlot) : "null")
                  << ", \"locks\": [";
            const char* between = "";
            for (const auto& [set, name] : { std::pair { st.note.has_value(), "note" }, { st.velocity.has_value(), "velocity" },
                                             { st.length.has_value(), "length" }, { st.sampleLock.has_value(), "sample" } })
                if (set) { steps << between << "\"" << name << "\""; between = ", "; }
            steps << "] }";
        }

        tracks << (t ? ",\n" : "") << "    {\n"
               << "      \"track\": " << jsonString (dtk::trackLabel (t)) << ",\n"
               << "      \"type\": " << (audio ? "\"audio\"" : "\"midi\"") << ",\n";
        if (audio)
            tracks << "      \"sample\": " << trackSlot << ",\n"
                   << "      \"sampleName\": " << orNull (sampleOf (trackSlot).name) << ",\n";
        else
            tracks << "      \"instrument\": " << orNull (instrument) << ",\n";
        tracks << "      \"defaults\": { \"note\": " << track.defaultNote()
               << ", \"velocity\": " << track.defaultVelocity()
               << ", \"length\": " << defaultLength (track) << " },\n"
               << "      \"swing\": " << (g.swingOverride ? str (*g.swingOverride) : "null") << ",\n"
               << "      \"timingShiftMs\": " << str (g.timingShiftMs) << ",\n"
               << "      \"length\": " << (g.length > 0 ? juce::String (g.length) : "null") << ",\n"
               << "      \"cutGroup\": " << jsonString (dtk::cutGroupName (g.cutGroup)) << ",\n"
               << "      \"steps\": [\n" << steps.toUTF8() << "\n      ]\n    }";
    }

    juce::String samples;
    for (int slot : used)
    {
        const auto ref = sampleOf (slot);
        samples << (samples.isEmpty() ? "" : ",\n") << "    { \"slot\": " << slot
                << ", \"name\": " << orNull (ref.name)
                << ", \"file\": " << orNull (ref.file) << " }";
    }

    juce::MemoryOutputStream out;
    out << "{\n"
        << "  \"format\": " << jsonString (formatTag) << ",\n"
        << "  \"version\": " << formatVersion << ",\n"
        << "  \"number\": " << context.number << ",\n"
        << "  \"name\": " << jsonString (pk.name()) << ",\n"
        << "  \"tempo\": " << str (ed.tempo()) << ",\n"
        << "  \"length\": " << ed.length() << ",\n"
        << "  \"swing\": " << str (groove.swing) << ",\n"
        << "  \"restart\": " << groove.restart << ",\n"
        << "  \"perTrack\": " << (groove.perTrack ? "true" : "false") << ",\n"
        << "  \"samples\": [" << (samples.isEmpty() ? "" : "\n" + samples + "\n  ") << "],\n"
        << "  \"tracks\": [\n" << tracks.toUTF8() << "\n  ],\n"
        << "  \"device\": {\n"
        << "    \"model\": " << (pk.pattern.version.device == dtk::Device::digitakt2
                                   ? "\"digitakt2\"" : "\"digitakt\"") << ",\n"
        << "    \"slot\": " << context.slot << ",\n"
        << "    \"patternData\": " << jsonString (base64 (pk.toBytes())) << ",\n"
        << "    \"patternDataSteps65to128\": "
        << (pk.second.empty() ? "null" : jsonString (base64 (pk.second.front().toBytes()))) << "\n"
        << "  }\n}\n";
    return out.toUTF8();
}

Loaded read (const juce::String& text)
{
    Loaded result;
    juce::var root;
    const auto parsed = juce::JSON::parse (text, root);

    if (parsed.failed()) { result.error = "not valid JSON: " + parsed.getErrorMessage(); return result; }
    if (root["format"].toString() != formatTag)
        { result.error = "not a pattern file from this editor"; return result; }
    if ((int) root["version"] > formatVersion)
        { result.error = "written by a newer version of this editor"; return result; }

    const auto* tracks = root["tracks"].getArray();
    if (tracks == nullptr) { result.error = "it has no tracks"; return result; }

    //== the starting point ===================================================
    dtk::PatternKit pk;
    try
    {
        const auto device = root["device"]["model"].toString() == "digitakt2"
                          ? dtk::Device::digitakt2 : dtk::Device::digitakt;
        const auto data = root["device"]["patternData"].toString();
        if (data.isNotEmpty())
        {
            pk = dtk::PatternKit::fromBytes (fromBase64 (data), device);
            const auto more = root["device"]["patternDataSteps65to128"].toString();
            if (more.isNotEmpty())
                pk.second.push_back (dtk::PatternKit::fromBytes (fromBase64 (more), device));
        }
        else
        {
            pk = dtk::blankPatternKit (dtk::latestDT1PatternVersion);
            result.notes.add ("no device data in the file, so sound settings are blank");
        }
    }
    catch (const std::exception& e)
    {
        result.error = juce::String ("its device data is damaged: ") + e.what();
        return result;
    }

    dtk::PatternEditor ed (pk);
    if (root["name"].isString() && root["name"].toString() != juce::String (pk.name()))
        ed.setName (root["name"].toString().toStdString());
    if (isNumber (root["tempo"]))
        ed.setTempo (juce::jlimit (30.0, 300.0, (double) root["tempo"]));
    ed.setLength (intIn (root["length"], 1, ed.stepCount(), ed.length()));

    if (isNumber (root["swing"]))
        result.groove.swing = dtk::Groove::clampSwing ((double) root["swing"]);
    result.groove.restart = intIn (root["restart"], 0, dtk::Groove::maxRestart, 0);
    result.groove.perTrack = (bool) root["perTrack"];
    result.slot = intIn (root["device"]["slot"], 0, 127, 0);

    if (const auto* list = root["samples"].getArray())
        for (const auto& s : *list)
            if (const int slot = intIn (s["slot"], 0, 127, 0); slot > 0)
                result.samples[slot] = { s["name"].isString() ? s["name"].toString() : "",
                                         s["file"].isString() ? s["file"].toString() : "" };

    //== the steps ============================================================
    bool lanesFull = false;

    for (int t = 0; t < juce::jmin (tracks->size(), ed.numTracks()); ++t)
    {
        const auto& track = tracks->getReference (t);
        const bool audio = ed.isAudioTrack (t);

        if (audio)
        {
            const int slot = intIn (track["sample"], 0, 127, ed.sampleSlot (t));
            if (slot != ed.sampleSlot (t)) ed.setSampleSlot (t, slot);
        }
        else if (t >= 8 && t < 16 && track["instrument"].isString())
            result.instruments[t - 8] = track["instrument"].toString();

        auto& defaults = pk.pattern.tracks[(size_t) t].skip2;
        const char* fields[] = { "note", "velocity", "length" };
        for (size_t i = 0; i < 3 && i < defaults.size(); ++i)
            defaults[i] = (uint8_t) intIn (track["defaults"][fields[i]], 0, 127, defaults[i]);

        auto& g = result.groove.tracks[(size_t) juce::jmin (t, dtk::Groove::maxTracks - 1)];
        if (isNumber (track["swing"]))
            g.swingOverride = dtk::Groove::clampSwing ((double) track["swing"]);
        if (isNumber (track["timingShiftMs"]))
            g.timingShiftMs = dtk::Groove::clampShift ((double) track["timingShiftMs"]);
        g.length = intIn (track["length"], 0, dtk::Groove::maxSteps, 0);
        for (auto c : { dtk::CutGroup::off, dtk::CutGroup::own, dtk::CutGroup::group1,
                        dtk::CutGroup::group2, dtk::CutGroup::group3, dtk::CutGroup::group4 })
            if (track["cutGroup"].toString() == dtk::cutGroupName (c)) g.cutGroup = c;

        // Index by step number: the order in the file does not matter, and a
        // step that is not listed is empty.
        const juce::var* byStep[128] = {};
        if (const auto* steps = track["steps"].getArray())
            for (const auto& s : *steps)
                if (const int n = intIn (s["step"], 0, 128, 0); n > 0) byStep[n - 1] = &s;

        const auto& tr = pk.pattern.tracks[(size_t) t];
        const int trackNote = tr.defaultNote(), trackVelocity = tr.defaultVelocity();
        const int trackLength = defaultLength (tr), trackSlot = audio ? ed.sampleSlot (t) : 0;

        for (int s = 0; s < ed.stepCount(); ++s)
        {
            const juce::var step = byStep[s] != nullptr ? *byStep[s] : juce::var();
            const auto* locks = step["locks"].getArray();

            auto lock = [&] (const char* field, int fallback) -> std::optional<int>
            {
                if (! isNumber (step[field])) return std::nullopt;
                const int v = intIn (step[field], 0, 127, fallback);
                if (v != fallback || (locks != nullptr && locks->contains (field))) return v;
                return std::nullopt;
            };

            const auto now = ed.get (t, s);

            // Only touch what differs, so an unedited file gives back exactly
            // the bytes it was saved from.
            const bool trig = (bool) step["trig"];
            if (trig != now.trig) ed.setTrig (t, s, trig);
            if (auto v = lock ("note", trackNote);         v != now.note)     ed.setNote (t, s, v);
            if (auto v = lock ("velocity", trackVelocity); v != now.velocity) ed.setVelocity (t, s, v);
            if (auto v = lock ("length", trackLength);     v != now.length)   ed.setStepLength (t, s, v);
            if (audio)
                if (auto v = lock ("sample", trackSlot); v != now.sampleLock)
                    lanesFull = ! ed.setSampleLock (t, s, v) || lanesFull;

            std::optional<int> pool;
            if (isNumber (step["soundPool"])) pool = intIn (step["soundPool"], 0, 127, 0);
            if (pool != now.sampleSlot) ed.setSoundPoolLock (t, s, pool);

            if (isNumber (step["probability"]))
            {
                const double p = dtk::Groove::clampProbability ((double) step["probability"] / 100.0);
                if (p < 1.0) g.setProbability (s, p);
            }
        }
    }

    if (lanesFull)
        result.notes.add ("some sample locks did not fit: a pattern has room for 80 lock lanes");

    result.kit = std::move (pk);
    return result;
}
}
