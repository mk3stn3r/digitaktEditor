/*
    Console.h - the few things about a console that differ between systems.
*/

#pragma once

#include <juce_core/juce_core.h>

namespace console
{
    /** The arguments as text, without the program's name. */
    juce::StringArray arguments (int argc, char** argv);

    /** Lets Windows consoles show UTF-8. Nothing to do elsewhere. */
    void useUtf8();

    /** Keeps an OS file for the emulated Digitakt and says how that went.
        Returns the program's exit code. */
    int addDigitaktOs (const juce::String& path);

    /** True when both input and output are a person's terminal. */
    bool isTerminal();

    /** Calls `handler` when the program is asked to end: Ctrl+C, a closed
        window, or `kill`. */
    void onQuit (void (*handler) (int));

    /** Sends everything written to stderr nowhere while it exists. ALSA, JUCE
        and the log write there, which would land in the middle of a picture. */
    class Quiet
    {
    public:
        Quiet();
        ~Quiet();
        /** One line to the real stderr. */
        void print (const juce::String& line) const;

    private:
        int real { -1 };
    };
}
