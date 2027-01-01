#include "Api.h"

#include "AppIconData.h"
#include "WebPage.h"

namespace
{
    juce::DynamicObject* object (juce::var& v)
    {
        auto* o = new juce::DynamicObject();
        v = juce::var (o);
        return o;
    }
    template <typename T>
    juce::var optional (const std::optional<T>& v) { return v ? juce::var (*v) : juce::var(); }
}

Api::Api (Session& s) : session (s)
{
    // Uploaded samples have to stay: a saved pattern refers to them by path.
    uploads = Session::folder().getChildFile ("Samples");
}

HttpResponse Api::handle (const HttpRequest& r)
{
    if (r.method == "GET" && r.path == "/")
        return HttpResponse::text (juce::String::fromUTF8 (webPage), "text/html; charset=utf-8");
    if (r.method == "GET" && r.path == "/icon.png")
    {
        HttpResponse icon;
        icon.type = "image/png";
        icon.body.append (appIcon, (size_t) appIconSize);
        return icon;
    }
    if (r.method == "GET" && r.path == "/state")
        return HttpResponse::text (juce::JSON::toString (state (r.query["rev"].getIntValue()), true));
    if (r.method == "GET" && r.path.startsWith ("/export/")) return exported (r);
    if (r.path.startsWith ("/emulator")) return emulator (r);
    if (r.method == "POST" && r.path == "/do")
    {
        const auto v = juce::JSON::parse (r.body.toString());
        if (! v.isObject()) return HttpResponse::text ("{}", "application/json", 400);
        command (v);
        ++session.changes;
        return HttpResponse::text (juce::JSON::toString (state (r.query["rev"].getIntValue()), true));
    }
    if (r.method == "POST" && (r.path == "/sample" || r.path == "/open")) return upload (r);
    return HttpResponse::text ("Nothing here", "text/plain", 404);
}

//==============================================================================
juce::var Api::state (int knownRevision)
{
    juce::var v;
    auto* o = object (v);
    auto& e = session.engine;
    o->setProperty ("rev", session.changes);
    o->setProperty ("version", DTK_VERSION);
    o->setProperty ("playing", e.isPlaying());
    o->setProperty ("rec", (int) session.live.mode());
    o->setProperty ("step", e.currentStep());
    o->setProperty ("since", (juce::int64) e.stepsSinceStart());
    o->setProperty ("loop", e.isLooping());
    o->setProperty ("tempo", session.tempo());
    o->setProperty ("status", session.status);
    o->setProperty ("error", session.statusIsError);
    o->setProperty ("canUndo", session.canUndo());
    o->setProperty ("canRedo", session.canRedo());
    o->setProperty ("gain", e.getGain());
    o->setProperty ("audio", session.audioDescription());

    juce::var link;
    auto* l = object (link);
    l->setProperty ("available", LinkSync::available());
    l->setProperty ("on", session.link.enabled());
    l->setProperty ("peers", session.link.peers());
    l->setProperty ("transport", session.link.startStopSync());
    o->setProperty ("link", link);

    juce::Array<juce::var> outs, ins;
    for (const auto& p : session.outputs) outs.add (p.name);
    for (const auto& p : session.inputs)  ins.add (p.name);
    o->setProperty ("outputs", outs);
    o->setProperty ("inputs", ins);
    o->setProperty ("output", session.outputIndex);
    o->setProperty ("emulator", session.emulatorOn());
    o->setProperty ("input", session.inputIndex);
    o->setProperty ("downloading", session.downloading());
    o->setProperty ("receiving", session.receiving());
    o->setProperty ("drive", e.remoteConfig().enabled);
    o->setProperty ("midiOut", e.remoteConfig().sendMidiTracks);

    // Also when a download or another browser made the change.
    if (knownRevision != session.changes) o->setProperty ("pattern", patternState());
    return v;
}

juce::var Api::patternState()
{
    juce::var v;
    auto* o = object (v);
    auto* p = session.pattern();
    if (p == nullptr) return v;
    auto& g = session.groove();
    const auto& pk = p->patternKit();
    const auto info = session.info (session.number());

    o->setProperty ("number", session.number());
    o->setProperty ("stored", info.stored);
    o->setProperty ("unsaved", info.unsaved);
    o->setProperty ("replaces", session.wouldReplaceAnother());
    o->setProperty ("name", juce::String (p->name()).trim());
    o->setProperty ("length", p->length());
    o->setProperty ("swing", g.swing);
    o->setProperty ("restart", g.restart);
    o->setProperty ("slot", session.dump() != nullptr ? session.dump()->index : 0);
    o->setProperty ("isLong", pk.isLong());

    juce::Array<juce::var> tracks;
    for (int t = 0; t < 16; ++t)
    {
        juce::var tv;
        auto* to = object (tv);
        const auto& tr = pk.pattern.tracks[(size_t) t];
        const auto& gt = g.tracks[(size_t) t];
        to->setProperty ("name", juce::String (dtk::trackLabel (t)));
        to->setProperty ("sample", t < 8 ? p->sampleSlot (t) : 0);
        to->setProperty ("note", tr.defaultNote());
        to->setProperty ("velocity", tr.defaultVelocity());
        to->setProperty ("length", gt.length);
        to->setProperty ("swing", optional (gt.swingOverride));
        to->setProperty ("shift", gt.timingShiftMs);
        to->setProperty ("cut", (int) gt.cutGroup);

        // Only the steps that say something: [step, on, note, vel, len, chance, sample]
        juce::Array<juce::var> steps;
        for (int s = 0; s < p->stepCount(); ++s)
        {
            const auto st = p->get (t, s);
            const int chance = juce::roundToInt (gt.probabilityAt (s) * 100.0);
            if (! st.trig && ! st.note && ! st.velocity && ! st.length && ! st.sampleLock && chance == 100) continue;
            steps.add (juce::Array<juce::var> { s, st.trig ? 1 : 0, optional (st.note), optional (st.velocity),
                                                optional (st.length), chance, optional (st.sampleLock) });
        }
        to->setProperty ("steps", steps);
        tracks.add (tv);
    }
    o->setProperty ("tracks", tracks);

    juce::Array<juce::var> samples, numbers;
    for (int s = SamplePool::firstUsableSlot; s <= SamplePool::lastUsableSlot; ++s)
        if (const auto& held = session.pool.slot (s); ! held.empty())
            samples.add (juce::Array<juce::var> { s, held.name, held.seconds() });
    o->setProperty ("samples", samples);
    for (int n = 1; n <= 99; ++n)
    {
        const auto i = session.info (n);
        numbers.add ((i.stored ? 1 : 0) + (i.unsaved ? 2 : 0));
    }
    o->setProperty ("numbers", numbers);
    return v;
}

//==============================================================================
void Api::command (const juce::var& c)
{
    auto* p = session.pattern();
    if (p == nullptr) return;
    auto& g = session.groove();
    const auto what = c["do"].toString();
    const int track = juce::jlimit (0, 15, (int) c["track"]);
    const int step  = juce::jlimit (0, 127, (int) c["step"]);
    const auto value = c["value"];
    const int number = value;
    const bool none = value.isVoid() || value.isUndefined();
    auto& gt = g.tracks[(size_t) track];

    auto change = [this] (auto&& edit) { session.aboutToEdit(); edit(); session.edited(); };
    auto inRange = [&] (int low, int high) -> std::optional<int>
        { return none ? std::nullopt : std::optional<int> (juce::jlimit (low, high, number)); };

    if      (what == "trig")     change ([&] { p->setTrig (track, step, value); });
    else if (what == "note")     change ([&] { p->setNote (track, step, inRange (0, 127)); });
    else if (what == "velocity") change ([&] { p->setVelocity (track, step, inRange (0, 127)); });
    else if (what == "length")   change ([&] { p->setStepLength (track, step, inRange (1, 127)); });
    else if (what == "chance")   change ([&] { gt.setProbability (step, juce::jlimit (0, 100, number) / 100.0); });
    else if (what == "sample")
    {
        if (track >= 8) return;
        change ([&]
        {
            if (! p->setSampleLock (track, step, inRange (1, 127)))
                session.say ("All 80 lock lanes of this pattern are in use.", true);
        });
    }
    else if (what == "clearStep")
        change ([&]
        {
            p->setNote (track, step, std::nullopt);
            p->setVelocity (track, step, std::nullopt);
            p->setStepLength (track, step, std::nullopt);
            if (track < 8) p->setSampleLock (track, step, std::nullopt);
        });
    else if (what == "clearTrack")  change ([&] { p->clearTrack (track); });
    else if (what == "trackSample") { if (track < 8) change ([&] { p->setSampleSlot (track, juce::jlimit (0, 127, number)); }); }
    else if (what == "trackLength") change ([&] { const int n = juce::jlimit (1, 128, number); gt.length = n == p->length() ? 0 : n; });
    else if (what == "trackSwing")  change ([&] { if (none) gt.swingOverride.reset(); else gt.swingOverride = dtk::Groove::clampSwing (value); });
    else if (what == "trackShift")  change ([&] { gt.timingShiftMs = dtk::Groove::clampShift (value); });
    else if (what == "trackCut")    change ([&] { gt.cutGroup = (dtk::CutGroup) juce::jlimit (0, 5, number); });
    else if (what == "swing")       change ([&] { g.swing = dtk::Groove::clampSwing (value); });
    else if (what == "patternLength") change ([&] { p->setLength (juce::jlimit (1, 128, number)); });
    else if (what == "name")        change ([&] { p->setName (value.toString().substring (0, 16).toUpperCase().toStdString()); });
    else if (what == "tempo")       session.setTempo (value);
    else if (what == "undo")        session.undo();
    else if (what == "redo")        session.redo();
    else if (what == "toggle")      session.togglePlay();
    else if (what == "play")        session.play();
    else if (what == "stop")        session.stop();
    else if (what == "record")      session.record (LiveRecorder::Mode::record);
    else if (what == "overdub")     session.record (LiveRecorder::Mode::overdub);
    else if (what == "pad")         session.pad (number);
    else if (what == "track")       session.selectedTrack.store (track);
    else if (what == "loop")        session.engine.setLooping (value);
    else if (what == "select")      session.selectNumber (number);
    else if (what == "save")        session.saveNumber();
    else if (what == "new")         session.newPattern();
    else if (what == "audition")    session.engine.triggerAudition (juce::jlimit (1, 127, number));
    else if (what == "clearSlot")   { session.pool.clearSlot (juce::jlimit (1, 127, number)); session.poolChanged(); }
    else if (what == "gain")        { session.engine.setGain ((float) juce::jlimit (0.0, 1.0, (double) value)); session.saveSettings(); }
    else if (what == "link")        session.setLink (value);
    else if (what == "linkTransport") session.setLinkStartStop (value);
    else if (what == "output")      session.openOutput (number);
    else if (what == "input")       session.openInput (number);
    else if (what == "drive")       session.setDriveDigitakt (value);
    else if (what == "midiOut")     session.setMidiTracksOut (value);
    else if (what == "download")
    {
        if (session.downloading()) { session.cancelDownload(); session.say ("Download stopped."); }
        else if (session.outputIndex < 0 || session.inputIndex < 0)
            session.say ("Choose a MIDI output and input first.", true);
        else if (number > 0) session.requestPattern (juce::jlimit (1, 128, number) - 1);
        else                 session.requestProject();
    }
    else if (what == "send")
    {
        if (session.outputIndex < 0) session.say ("Choose a MIDI output first.", true);
        else                         session.send (value);
    }
}

//==============================================================================
/** The emulated Digitakt's front: GET asks for it, POST presses keys first. */
HttpResponse Api::emulator (const HttpRequest& r)
{
    auto& device = session.emulated();
    const bool post = r.method == "POST";
    if (post && (r.path == "/emulator/os" || r.path == "/emulator/sample"))
    {
        const auto name = juce::File::createLegalFileName (
            r.query["name"].replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false)).trim();
        if (r.path == "/emulator/os")
        {
            const juce::TemporaryFile temp (".syx");
            temp.getFile().replaceWithData (r.body.getData(), r.body.getSize());
            if (const auto result = EmulatedDigitakt::addOs (temp.getFile()); result.failed()) session.say (result.getErrorMessage(), true);
            else if (const auto problem = session.switchEmulatorOn(); problem.isNotEmpty())    session.say (problem, true);
        }
        else
        {
            const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("digitakt-web", "");
            const auto file = folder.getChildFile (name);
            if (name.isEmpty() || name.startsWithChar ('.') || folder.createDirectory().failed()
                || ! file.replaceWithData (r.body.getData(), r.body.getSize()))
                session.say ("Could not take " + name, true);
            else
                waiting.add (file);
            // All of them at once.
            if (r.query["last"] == "1" && ! waiting.isEmpty())
                device.addSamples (waiting, [this, files = waiting] (const juce::String& said)
                {
                    for (const auto& f : files) f.getParentDirectory().deleteRecursively();
                    session.say (said);
                });
            if (r.query["last"] == "1") waiting.clear();
        }
        ++session.changes;
    }
    else if (post && r.path == "/emulator")
    {
        const auto events = juce::JSON::parse (r.body.toString());
        if (const auto* list = events.getArray())
            for (const auto& e : *list)
            {
                const auto what = e[0].toString();
                const int number = e[1], value = e[2];
                if (what == "key" && number > 0 && number < digiemu::numKeys) device.key (number, value != 0);
                if (what == "turn" && number >= 0 && number < digiemu::numKnobs) device.turn (number, juce::jlimit (-50, 50, value));
                if (what == "power")
                {
                    if (number == 0) session.switchEmulatorOff();
                    else if (const auto problem = session.switchEmulatorOn(); problem.isNotEmpty()) session.say (problem, true);
                    ++session.changes;
                }
            }
    }
    else if (r.method != "GET" || r.path != "/emulator") return HttpResponse::text ("Nothing here", "text/plain", 404);

    device.picture (picture);
    juce::var v;
    auto* o = object (v);
    o->setProperty ("on", session.emulatorOn());
    o->setProperty ("running", device.state() == EmulatedDigitakt::State::running);
    o->setProperty ("hasOs", EmulatedDigitakt::hasOs());
    o->setProperty ("text", device.text());
    o->setProperty ("number", (int) picture.number);
    if ((int) picture.number != r.query["have"].getIntValue())
    {
        juce::String dots;
        for (const auto& row : picture.screen)
            for (size_t x = 0; x < row.size(); x += 4)
                dots << juce::String::toHexString (row[x] * 8 + row[x + 1] * 4 + row[x + 2] * 2 + row[x + 3]);
        o->setProperty ("screen", dots);
        juce::Array<juce::var> lights;
        for (int k = 0; k < digiemu::numKeys; ++k)
        {
            const int led = digiemu::Digitakt::ledOf (k);
            lights.add (led >= 0 ? (int) (picture.leds[(size_t) led] & 0xffffff) : 0);
        }
        for (int i = 0; i < 4; ++i) lights.add ((int) (picture.leds[(size_t) (43 - i)] & 0xffffff));
        o->setProperty ("lights", lights);
    }
    return HttpResponse::text (juce::JSON::toString (v, true));
}

//==============================================================================
HttpResponse Api::upload (const HttpRequest& r)
{
    // A name from outside: only its last part, and only harmless characters.
    const auto name = juce::File::createLegalFileName (
        r.query["name"].replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false)).trim();
    if (name.isEmpty() || name.startsWithChar ('.') || r.body.isEmpty())
        return HttpResponse::text ("A file and its name are needed", "text/plain", 400);
    const auto extension = name.fromLastOccurrenceOf (".", true, false).toLowerCase();

    if (r.path == "/sample")
    {
        const int slot = r.query["slot"].getIntValue();
        if (! juce::StringArray ({ ".wav", ".aif", ".aiff", ".flac", ".ogg", ".mp3" }).contains (extension)
            || ! SamplePool::isUsableSlot (slot))
            session.say (name + " is not an audio file this can read.", true);
        else if (uploads.createDirectory().failed())
            session.say ("Could not create " + uploads.getFullPathName(), true);
        else
        {
            // The same file again is the same sample; another of that name is not.
            auto file = uploads.getChildFile (name);
            juce::MemoryBlock there;
            if (file.existsAsFile() && ! (file.loadFileAsData (there) && there == r.body))
                file = file.getNonexistentSibling();
            if (! file.replaceWithData (r.body.getData(), r.body.getSize()))
                session.say ("Could not write " + file.getFullPathName(), true);
            else if (! session.loadSample (slot, file))
                file.deleteFile();
        }
    }
    else
    {
        if (! juce::StringArray ({ ".json", ".syx", ".mid", ".midi" }).contains (extension))
            session.say (name + " is not a pattern or MIDI file.", true);
        else
        {
            const juce::TemporaryFile temp (extension);
            temp.getFile().replaceWithData (r.body.getData(), r.body.getSize());
            const bool midi = extension.startsWith (".mid");
            const bool ok = midi ? session.importMidi (temp.getFile()).isNotEmpty()
                                 : session.open (temp.getFile());
            session.forgetFile();               // it is about to be deleted
            session.say (ok ? name + (midi ? " imported." : " opened.")
                            : session.status.replace (temp.getFile().getFileName(), name), ! ok);
        }
    }
    ++session.changes;
    return HttpResponse::text (juce::JSON::toString (state (0), true));
}

HttpResponse Api::exported (const HttpRequest& r)
{
    const auto kind = r.path.fromLastOccurrenceOf ("/", false, false);
    const auto base = "pattern-" + juce::String (session.number()).paddedLeft ('0', 2);
    const juce::TemporaryFile temp ("." + kind);
    const auto file = temp.getFile();
    const int repeat = juce::jlimit (1, 64, r.query.containsKey ("repeat") ? r.query["repeat"].getIntValue()
                                                                          : session.defaultRepetitions());
    bool ok = false;
    HttpResponse response;
    if (kind == "wav")
    {
        ok = session.exportWav (file, r.query["loop"] == "1", repeat);
        response.type = "audio/wav";
    }
    else if (kind == "mid")
    {
        dtk::gmidi::Options o;
        o.repetitions = repeat;
        ok = session.exportMidi (file, o);
        response.type = "audio/midi";
    }
    else if (kind == "syx" || kind == "json")
    {
        const auto text = session.serialised (kind == "json");
        response.type = kind == "json" ? "application/json" : "application/octet-stream";
        response.body = text;
        response.fileName = base + "." + kind;
        return response;
    }
    if (! ok) return HttpResponse::text (session.status, "text/plain; charset=utf-8", 400);
    file.loadFileAsData (response.body);
    response.fileName = base + "." + kind;
    session.say ("Exported " + response.fileName + ".");
    return response;
}
