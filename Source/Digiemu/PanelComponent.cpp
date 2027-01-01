/*
    PanelComponent.cpp

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "PanelComponent.h"

using namespace digiemu;

namespace
{
    const juce::Colour background { 0xff121519 }, face { 0xff232830 }, edge { 0xff363d48 }, text { 0xffd3dae4 },
                       dim { 0xff7a8594 }, amber { 0xffffb638 }, glass { 0xff05070a }, lit { 0xffe9edf2 };

    juce::Font plain (float size)  { return juce::Font (juce::FontOptions (size)); }
    juce::Font strong (float size) { return juce::Font (juce::FontOptions (size, juce::Font::bold)); }
}

namespace
{
    /** The computer's keys. They stay down as long as one holds them, so that
        FUNC and the like can be held while clicking something else. */
    struct Typed { int code; const char* name; int key; };
    const Typed typing[] = {
        { 'F', "F", keyFunc }, { 'P', "P", keyPtn }, { 'B', "B", keyBank }, { 'T', "T", keyTrk }, { 'M', "M", keyTempo },
        { 'R', "R", keyRecord }, { 'S', "S", keyStop }, { juce::KeyPress::spaceKey, "Space", keyPlay },
        { juce::KeyPress::returnKey, "Enter", keyYes }, { juce::KeyPress::backspaceKey, "Bksp", keyNo },
        { juce::KeyPress::upKey, "", keyUp }, { juce::KeyPress::downKey, "", keyDown },
        { juce::KeyPress::leftKey, "", keyLeft }, { juce::KeyPress::rightKey, "", keyRight } };

    int keyFor (const juce::KeyPress& k)
    {
        const auto mods = k.getModifiers();
        const int code = k.getKeyCode();
        const bool ctrl = mods.isCtrlDown() || mods.isCommandDown();
        if (code >= '1' && code <= '8' && ! mods.isAltDown()) return keyStep1 + code - '1' + (ctrl ? 8 : 0);
        if (ctrl || mods.isAltDown()) return 0;
        const int upper = code < 128 ? (int) juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code) : code;
        for (const auto& t : typing) if (t.code == upper) return t.key;
        return 0;
    }

    juce::String typedName (int key)
    {
        if (key >= keyStep1 + 8 && key < keyStep1 + 16) return (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0
                                                               ? "Cmd " + juce::String (key - keyStep1 - 7) : "Ctrl " + juce::String (key - keyStep1 - 7);
        for (const auto& t : typing) if (t.key == key) return t.name;
        return {};
    }
}

PanelComponent::PanelComponent (EmulatedDigitakt& d) : instrument (d)
{
    setWantsKeyboardFocus (true);
    setOpaque (true);

    screen = { 168.0f, 58.0f, 384.0f, 192.0f };
    samplesArea = { 740.0f, 12.0f, 120.0f, 24.0f };
    powerArea   = { 872.0f, 12.0f, 88.0f, 24.0f };

    const auto key = [this] (int k, float x, float y, float w, float h, const char* name, const char* second = "")
        { buttons.push_back ({ k, { x, y, w, h }, name, second }); };

    const struct { int k; const char* name; const char* second; } row[] = {
        { keyFunc, "FUNC", "" }, { keySong, "SONG", "" }, { keyGlobal, "GLOBAL", "" }, { keySample, "SAMPLE", "" }, { keyTempo, "TEMPO", "TAP" },
        { keyTrig, "TRIG", "QUANTIZE" }, { keySrc, "SRC", "ASSIGN" }, { keyFltr, "FLTR", "SETUP" }, { keyAmp, "AMP", "SETUP" },
        { keyLfo, "LFO", "SETUP" }, { keyPage, "PAGE", "SCALE" } };
    for (int i = 0; i < 11; ++i) key (row[i].k, 20.0f + 86.0f * (float) i, 290.0f, 78.0f, 34.0f, row[i].name, row[i].second);

    key (keyBank, 20, 350, 78, 34, "BANK", "MUTE");       key (keyPtn, 106, 350, 78, 34, "PTN", "PATTERN");
    key (keyTrk, 192, 350, 78, 34, "TRK", "TRACK");
    key (keyRecord, 300, 350, 64, 34, "REC", "COPY");      key (keyPlay, 372, 350, 64, 34, "PLAY", "CLEAR");
    key (keyStop, 444, 350, 64, 34, "STOP", "PASTE");
    key (keyYes, 566, 350, 78, 34, "YES", "RELOAD");       key (keyNo, 652, 350, 78, 34, "NO", "");
    key (keyLeft, 774, 371, 54, 25, "LEFT");               key (keyUp, 836, 342, 54, 25, "UP");
    key (keyDown, 836, 371, 54, 25, "DOWN");               key (keyRight, 898, 371, 54, 25, "RIGHT");
    for (int i = 0; i < 16; ++i)
        key (keyStep1 + i, 20.0f + 118.5f * (float) (i % 8), 414.0f + 74.0f * (float) (i / 8), 110.0f, 62.0f, digiemu::Digitakt::keyName (keyStep1 + i));

    dials.push_back ({ volumeKnob, 0, { 84, 96 }, 27, "VOLUME" });
    dials.push_back ({ knobLevel, 0, { 84, 196 }, 27, "LEVEL/DATA" });
    for (int i = 0; i < 8; ++i)
        dials.push_back ({ knobA + i, keyKnobA + i, { 626.0f + 98.0f * (float) (i % 4), i < 4 ? 96.0f : 196.0f }, 27, juce::String::charToString ((juce::juce_wchar) ('A' + i)) });

    instrument.addChangeListener (this);
    setSize (baseWidth, baseHeight);
    startTimerHz (30);
}

PanelComponent::~PanelComponent()
{
    instrument.removeChangeListener (this);
    release();
    for (auto& h : held) instrument.key (h.first, false);
}

void PanelComponent::resized()
{
    const auto s = juce::jmin ((float) getWidth() / baseWidth, (float) getHeight() / baseHeight);
    toScreen = juce::AffineTransform::scale (s).translated (0.5f * ((float) getWidth() - s * baseWidth), 0.5f * ((float) getHeight() - s * baseHeight));
    toBase = toScreen.inverted();
}

void PanelComponent::timerCallback()
{
    if (instrument.picture (picture)) repaint();
    if (! typed.empty()) letGoTyped (false);

    // Keys belong to this as soon as its window is in front, without a click.
    if (auto* window = getPeer(); window != nullptr && window->isFocused() && ! hasKeyboardFocus (true) && juce::Component::getCurrentlyModalComponent() == nullptr)
        grabKeyboardFocus();
    if (noteUntil != 0 && juce::Time::getMillisecondCounter() > noteUntil) { noteUntil = 0; note.clear(); repaint(); }
}

//== drawing ===================================================================
void PanelComponent::paint (juce::Graphics& g)
{
    g.fillAll (background);
    g.addTransform (toScreen);

    g.setColour (text);
    g.setFont (strong (18.0f));
    g.drawText ("digiemu", 22, 10, 90, 28, juce::Justification::centredLeft);
    g.setColour (dim);
    g.setFont (plain (12.0f));
    const auto state = instrument.state();
    const bool running = state == EmulatedDigitakt::State::running;
    auto line = running || instrument.text().isNotEmpty() ? instrument.text() : juce::String();
    if (line.isEmpty()) line = state == EmulatedDigitakt::State::off ? "off" : "starting";
    if (running) line << "  -  emulated, not by Elektron";
    g.drawText (line, 104, 11, 600, 28, juce::Justification::centredLeft);

    const auto small = [&] (juce::Rectangle<float> r, const juce::String& t, bool on)
    {
        g.setColour (face); g.fillRoundedRectangle (r, 4.0f);
        g.setColour (edge); g.drawRoundedRectangle (r, 4.0f, 1.0f);
        g.setColour (on ? text : dim.withAlpha (0.5f));
        g.setFont (strong (11.0f));
        g.drawText (t, r, juce::Justification::centred);
    };
    small (samplesArea, "LOAD SAMPLES...", running);
    small (powerArea, "CHANGE OS...", state != EmulatedDigitakt::State::starting);

    paintScreen (g);
    for (const auto& d : dials) paintDial (g, d);
    for (const auto& b : buttons) paintButton (g, b);

    // Which page of the pattern is shown: four small lights over PAGE.
    for (int i = 0; i < 4; ++i)
    {
        const juce::Rectangle<float> r (893.0f + 17.0f * (float) i, 276.0f, 8.0f, 8.0f);
        const auto c = picture.leds[(size_t) (43 - i)];
        g.setColour (c > 0x202020 ? juce::Colour (0xff000000u | c) : face);
        g.fillEllipse (r);
    }

    g.setColour (note.isNotEmpty() ? amber : dim);
    g.setFont (plain (11.5f));
    g.drawText (note.isNotEmpty() ? note : juce::String ("The letters on the keys work on the keyboard, and hold them: F + click is FUNC + that key. Drag or scroll a knob, click presses it."),
                20, 564, 940, 18, juce::Justification::centredLeft);
}

void PanelComponent::paintScreen (juce::Graphics& g)
{
    g.setColour (glass);
    g.fillRoundedRectangle (screen.expanded (12.0f), 6.0f);
    g.setColour (edge);
    g.drawRoundedRectangle (screen.expanded (12.0f), 6.0f, 1.0f);

    const auto state = instrument.state();
    if (state == EmulatedDigitakt::State::running)
    {
        g.setColour (lit);
        const float u = screen.getWidth() / 128.0f;
        juce::RectangleList<float> dots;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 128; ++x)
            {
                if (picture.screen[(size_t) y][(size_t) x] == 0) continue;
                const int from = x;
                while (x < 128 && picture.screen[(size_t) y][(size_t) x] != 0) ++x;
                dots.addWithoutMerging ({ screen.getX() + u * (float) from, screen.getY() + u * (float) y, u * (float) (x - from), u });
            }
        g.fillRectList (dots);
        return;
    }

    auto r = screen.reduced (14.0f);
    const bool hasOs = EmulatedDigitakt::hasOs();
    osArea = {};
    if (hasOs && state != EmulatedDigitakt::State::failed)
    {
        g.setColour (text);
        g.setFont (plain (15.0f));
        g.drawFittedText (instrument.text().isNotEmpty() ? instrument.text() : juce::String (state == EmulatedDigitakt::State::off ? "Off" : "Starting..."),
                          r.toNearestInt(), juce::Justification::centred, 4);
        return;
    }
    osArea = r.removeFromBottom (34.0f).withSizeKeepingCentre (190.0f, 30.0f);
    g.setColour (text);
    g.setFont (plain (14.0f));
    g.drawFittedText (hasOs ? instrument.text()
                            : juce::String ("This plays the Digitakt's own operating system, which is Elektron's and not included.\n\n"
                                            "Download \"Digitakt OS\" from the support page on elektron.se and choose the .syx file, or drop it here. It was tried with 1.53 and 1.54."),
                      r.toNearestInt(), juce::Justification::centred, 8);
    g.setColour (amber);
    g.fillRoundedRectangle (osArea, 4.0f);
    g.setColour (background);
    g.setFont (strong (13.0f));
    g.drawText (hasOs ? "CHOOSE ANOTHER FILE..." : "CHOOSE THE FILE...", osArea, juce::Justification::centred);
}

void PanelComponent::paintButton (juce::Graphics& g, const Button& b)
{
    const bool down = held.count (b.key) > 0;
    const int led = Digitakt::ledOf (b.key);
    const auto rgb = led >= 0 && instrument.state() == EmulatedDigitakt::State::running ? picture.leds[(size_t) led] : 0u;
    const juce::Colour light (0xff000000u | rgb);
    const bool on = light.getPerceivedBrightness() > 0.15f;
    auto fill = on ? face.interpolatedWith (light, 0.62f) : face;
    if (down) fill = fill.brighter (0.35f);

    g.setColour (fill);
    g.fillRoundedRectangle (b.area, 5.0f);
    g.setColour (down ? amber : on ? light : edge);
    g.drawRoundedRectangle (b.area, 5.0f, down ? 2.0f : 1.0f);

    const auto ink = fill.getPerceivedBrightness() > 0.5f ? background : text;
    const bool step = b.key >= keyStep1 && b.key < keyStep1 + 16;
    g.setColour (b.key == keyFunc && ! on ? amber : ink);
    if (b.key == keyUp || b.key == keyDown || b.key == keyLeft || b.key == keyRight)
    {
        juce::Path p;
        p.addTriangle (-5.0f, 4.0f, 5.0f, 4.0f, 0.0f, -5.0f);
        const float turns = b.key == keyUp ? 0.0f : b.key == keyRight ? 0.25f : b.key == keyDown ? 0.5f : 0.75f;
        g.fillPath (p, juce::AffineTransform::rotation (turns * juce::MathConstants<float>::twoPi).translated (b.area.getCentre()));
    }
    else
    {
        g.setFont (strong (step ? 15.0f : 12.0f));
        g.drawText (b.name, b.area, juce::Justification::centred);
    }
    if (const auto t = typedName (b.key); t.isNotEmpty())
    {
        g.setColour (ink.withAlpha (0.55f));
        g.setFont (plain (9.0f));
        g.drawText (t, b.area.reduced (5.0f, 2.0f), juce::Justification::topLeft);
    }
    if (b.second.isNotEmpty())
    {
        g.setColour (dim);
        g.setFont (plain (9.5f));
        g.drawText (b.second, b.area.translated (0, b.area.getHeight() + 1.0f).withHeight (13.0f), juce::Justification::centred);
    }
}

void PanelComponent::paintDial (juce::Graphics& g, const Dial& d)
{
    const juce::Rectangle<float> r (d.centre.x - d.radius, d.centre.y - d.radius, 2.0f * d.radius, 2.0f * d.radius);
    const bool down = d.push != 0 && held.count (d.push) > 0;
    g.setColour (down ? face.brighter (0.3f) : face);
    g.fillEllipse (r);
    g.setColour (down ? amber : edge.brighter (0.2f));
    g.drawEllipse (r, down ? 2.0f : 1.5f);

    const auto angle = d.knob == volumeKnob ? -2.4f + 4.8f * juce::jmin (1.0f, instrument.volume.load() / 1.5f) : (float) d.angle;
    const auto tip = d.centre.getPointOnCircumference (d.radius - 4.0f, angle), from = d.centre.getPointOnCircumference (d.radius - 14.0f, angle);
    g.setColour (text);
    g.drawLine ({ from, tip }, 3.0f);
    g.setColour (dim);
    g.setFont (strong (11.0f));
    g.drawText (d.name, juce::Rectangle<float> (100.0f, 14.0f).withCentre ({ d.centre.x, d.centre.y + d.radius + 12.0f }), juce::Justification::centred);
}

//== playing it ================================================================
void PanelComponent::set (int k, bool down)
{
    if (k == 0) return;
    instrument.key (k, down);
    if (! down) held.erase (k); else held.emplace (k, false);
    repaint();
}

void PanelComponent::release()
{
    if (const int k = std::exchange (pressed, 0); k != 0)
        if (const auto h = held.find (k); h != held.end() && ! h->second) set (k, false);
}

PanelComponent::Dial* PanelComponent::dialAt (juce::Point<float> p)
{
    for (auto& d : dials) if (d.centre.getDistanceFrom (p) <= d.radius + 4.0f) return &d;
    return nullptr;
}

void PanelComponent::turn (Dial& d, double notches)
{
    if (d.knob == volumeKnob)
    {
        instrument.volume.store (juce::jlimit (0.0f, 1.5f, instrument.volume.load() + 0.03f * (float) notches));
        repaint();
        return;
    }
    rest += notches;
    const int whole = (int) rest;
    if (whole == 0) return;
    rest -= whole;
    instrument.turn (d.knob, whole);
    d.angle += whole * juce::MathConstants<double>::twoPi / 24.0;
    repaint();
}

void PanelComponent::mouseDown (const juce::MouseEvent& e)
{
    const auto p = base (e);
    if (! osArea.isEmpty() && osArea.contains (p)) { chooseOs(); return; }
    if (samplesArea.contains (p)) { chooseSamples(); return; }
    if (powerArea.contains (p) && instrument.state() != EmulatedDigitakt::State::starting) { chooseOs(); return; }
    if (auto* d = dialAt (p)) { turning = d; dragged = rest = 0.0; lastY = p.y; return; }
    for (const auto& b : buttons)
        if (b.area.contains (p))
        {
            if (const auto h = held.find (b.key); h != held.end()) { set (b.key, false); return; }
            set (b.key, true);
            pressed = b.key;
            // Right-click does the same as shift, for playing with one hand.
            if (e.mods.isShiftDown() || e.mods.isPopupMenu()) held[b.key] = true;
            return;
        }
}

void PanelComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (turning == nullptr) return;
    const auto y = base (e).y;
    const auto moved = lastY - y;
    lastY = y;
    dragged += std::abs (moved);
    if (dragged > 3.0) turn (*turning, moved / (e.mods.isShiftDown() ? 16.0 : 4.0));
}

void PanelComponent::mouseUp (const juce::MouseEvent&)
{
    if (auto* d = std::exchange (turning, nullptr); d != nullptr)
    {
        if (dragged > 3.0) return;
        if (d->knob == volumeKnob) { instrument.volume.store (1.0f); repaint(); return; }
        if (d->push == 0) return;
        set (d->push, true);
        juce::Timer::callAfterDelay (120, [safe = juce::Component::SafePointer<PanelComponent> (this), k = d->push] { if (safe != nullptr) safe->set (k, false); });
        return;
    }
    release();
}

void PanelComponent::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (auto* d = dialAt (base (e)))
    {
        const double amount = (w.isReversed ? -1.0 : 1.0) * (double) w.deltaY;
        if (w.isSmooth) turn (*d, amount * 20.0);
        else if (std::abs (amount) > 0.0) { rest = 0.0; turn (*d, amount > 0 ? 1.0 : -1.0); }
    }
}

bool PanelComponent::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
    {
        for (auto& t : typed) t.second.key = 0;
        const auto all = held;
        for (auto& h : all) set (h.first, false);
        return true;
    }
    const int key = keyFor (k);
    if (key == 0) return false;
    // The system repeats a key that is held.
    const auto [hold, fresh] = typed.emplace (k.getKeyCode(), Hold { key, 0 });
    if (fresh) set (key, true); else hold->second.upSince = 0;
    return true;
}

void PanelComponent::letGoTyped (bool all)
{
    const auto now = juce::jmax (1u, juce::Time::getMillisecondCounter());
    for (auto t = typed.begin(); t != typed.end();)
    {
        auto& hold = t->second;
        if (! all)
        {
            if (juce::KeyPress::isKeyCurrentlyDown (t->first)) { hold.upSince = 0; ++t; continue; }
            if (hold.upSince == 0) hold.upSince = now;
            if (now - hold.upSince < 25) { ++t; continue; }
        }
        const int key = hold.key;
        t = typed.erase (t);
        if (key != 0) set (key, false);
    }
}

//== files =====================================================================
bool PanelComponent::isInterestedInFileDrag (const juce::StringArray&) { return instrument.state() != EmulatedDigitakt::State::starting; }

void PanelComponent::filesDropped (const juce::StringArray& names, int, int)
{
    juce::Array<juce::File> files;
    for (const auto& n : names) files.add (juce::File (n));
    if (files.size() == 1 && files[0].hasFileExtension ("syx")) useOs (files[0]);
    else addSamples (files);
}

void PanelComponent::chooseSamples()
{
    if (instrument.state() != EmulatedDigitakt::State::running) return;
    chooser = std::make_unique<juce::FileChooser> ("Samples for the +Drive", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
        [safe = juce::Component::SafePointer<PanelComponent> (this)] (const juce::FileChooser& fc) { if (safe != nullptr) safe->addSamples (fc.getResults()); });
}

void PanelComponent::addSamples (const juce::Array<juce::File>& files)
{
    if (files.isEmpty() || instrument.state() != EmulatedDigitakt::State::running) return;
    instrument.addSamples (files, [safe = juce::Component::SafePointer<PanelComponent> (this)] (const juce::String& t)
    {
        if (safe == nullptr) return;
        if (t.contains ("\n")) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Load samples", t, {}, safe);
        else { safe->note = t; safe->noteUntil = juce::Time::getMillisecondCounter() + 15000; safe->repaint(); }
    });
}

void PanelComponent::chooseOs()
{
    chooser = std::make_unique<juce::FileChooser> ("The Digitakt OS from elektron.se (.syx)", EmulatedDigitakt::whereToLook(), "*.syx");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<PanelComponent> (this)] (const juce::FileChooser& fc)
        { if (safe != nullptr && fc.getResult() != juce::File()) safe->useOs (fc.getResult()); });
}

void PanelComponent::useOs (const juce::File& f)
{
    if (instrument.state() != EmulatedDigitakt::State::running) { takeOs (f); return; }
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Change the OS", EmulatedDigitakt::aboutChangingOs(), "Change", "Cancel", this,
        juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<PanelComponent> (this), f] (int ok) { if (ok != 0 && safe != nullptr) safe->takeOs (f); }));
}

void PanelComponent::takeOs (const juce::File& f)
{
    if (const auto r = EmulatedDigitakt::addOs (f); r.failed())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Digitakt OS", r.getErrorMessage(), {}, this);
        return;
    }
    instrument.changeOs();
    repaint();
}
