/*
    digitakt-tui - the pattern editor for a terminal. Needs no X server.
*/

#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <unistd.h>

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
            "  digitakt-tui --version | --help\n";
    }
}

int main (int argc, char** argv)
{
    juce::String pattern, wav, midi;
    bool loop = false;
    int repeat = 0;
    for (int i = 1; i < argc; ++i)
    {
        const juce::String a = juce::CharPointer_UTF8 (argv[i]);
        const juce::String next = i + 1 < argc ? juce::String (juce::CharPointer_UTF8 (argv[i + 1])) : juce::String();
        if (a == "--help" || a == "-h") { usage(); return 0; }
        if (a == "--version") { std::cout << DTK_VERSION "\n"; return 0; }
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
    if (! batch && ! (isatty (0) && isatty (1)))
        { std::cerr << "digitakt-tui needs a terminal. See --help for use in scripts.\n"; return 2; }

    // ALSA, JUCE and the log write to stderr, which would land in the picture.
    const int realStderr = dup (2);
    const int sinkFd = ::open ("/dev/null", O_WRONLY);
    if (sinkFd >= 0) { dup2 (sinkFd, 2); ::close (sinkFd); }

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
            auto report = [&] { dprintf (realStderr, "%s\n", session.status.toRawUTF8()); };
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
            for (const int s : { SIGTERM, SIGHUP, SIGINT }) std::signal (s, onSignal);
            dtklog::setCrashHook ([] { term::close(); });
            term::open();
            Tui (session).run (quitRequested);
            term::close();
        }
    }
    dup2 (realStderr, 2);
    return result;
}
