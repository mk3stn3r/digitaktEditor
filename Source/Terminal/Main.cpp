/*
    digitakt-tui - the pattern editor for a terminal. Needs no X server.
*/

#include <atomic>
#include <iostream>

#include "../Headless/Console.h"
#include "../Log.h"
#include "Tui.h"

namespace
{
    std::atomic<bool> quitRequested { false };
    void onSignal (int) { quitRequested.store (true); }

    void usage()
    {
        std::cout <<
            "digitakt-tui " DTK_VERSION " - Digitakt Pattern Editor for the terminal\n\n"
            "  digitakt-tui [pattern.json | pattern.syx | 1-99]\n\n"
            "Without opening the screen:\n"
            "  digitakt-tui <pattern> --render out.wav [--loop] [--repeat N]\n"
            "  digitakt-tui <pattern> --midi out.mid [--repeat N]\n"
            "  digitakt-tui --digitakt-os FILE   (for the emulated Digitakt, from elektron.se)\n"
            "  digitakt-tui --version | --help\n";
    }
}

int main (int argc, char** argv)
{
    juce::String pattern, wav, midi;
    bool loop = false;
    int repeat = 0;
    console::useUtf8();
    const auto args = console::arguments (argc, argv);
    for (int i = 0; i < args.size(); ++i)
    {
        const auto a = args[i], next = args[i + 1];
        if (a == "--help" || a == "-h") { usage(); return 0; }
        if (a == "--version") { std::cout << DTK_VERSION "\n"; return 0; }
        if (a == "--digitakt-os" && next.isNotEmpty()) return console::addDigitaktOs (next);
        if (a == "--loop") loop = true;
        else if ((a == "--render" || a == "--midi" || a == "--repeat") && next.isNotEmpty())
        {
            if (a == "--render") wav = next;
            else if (a == "--midi") midi = next;
            else repeat = next.getIntValue();
            ++i;
        }
        else if (a.startsWith ("-")) { std::cerr << "Unknown option " << a << "\n\n"; usage(); return 2; }
        else pattern = a;
    }

    const bool batch = wav.isNotEmpty() || midi.isNotEmpty();
    if (! batch && ! console::isTerminal())
        { std::cerr << "digitakt-tui needs a terminal. See --help for use in scripts.\n"; return 2; }

    const console::Quiet quiet;
    const juce::ScopedJuceInitialiser_GUI juceUp;       // the message loop, no GUI
    dtklog::start();
    int result = 0;
    {
        Session session;
        const auto here = juce::File::getCurrentWorkingDirectory();
        bool ok = true;
        if (pattern.isNotEmpty())
        {
            if (pattern.containsOnly ("0123456789")) session.selectNumber (pattern.getIntValue());
            else ok = session.open (here.getChildFile (pattern));
        }

        if (batch)
        {
            auto report = [&] { quiet.print (session.status); };
            if (ok && wav.isNotEmpty())
            {
                ok = session.exportWav (here.getChildFile (wav), loop, repeat > 0 ? repeat : session.defaultRepetitions());
                if (ok) report();
            }
            if (ok && midi.isNotEmpty())
            {
                dtk::gmidi::Options o;
                o.repetitions = repeat > 0 ? repeat : session.defaultRepetitions();
                ok = session.exportMidi (here.getChildFile (midi), o);
                if (ok) report();
            }
            if (! ok) { report(); result = 1; }
        }
        else
        {
            console::onQuit (onSignal);
            dtklog::setCrashHook ([] { term::close(); });
            term::open();
            Tui (session).run (quitRequested);
            term::close();
        }
    }
    return result;
}
