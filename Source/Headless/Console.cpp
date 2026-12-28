#include "Console.h"

#include <juce_events/juce_events.h>

#include <csignal>
#include <cstdio>
#include <fcntl.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <io.h>
#else
 #include <unistd.h>
#endif

namespace console
{

#if JUCE_WINDOWS
 namespace sys
 {
     int dup (int f)                             { return ::_dup (f); }
     int dup2 (int from, int to)                 { return ::_dup2 (from, to); }
     int isatty (int f)                          { return ::_isatty (f); }
     int openNull()                              { return ::_open ("NUL", _O_WRONLY); }
     void close (int f)                          { ::_close (f); }
     void write (int f, const char* d, size_t n) { ::_write (f, d, (unsigned int) n); }
 }
#else
 namespace sys
 {
     int dup (int f)                             { return ::dup (f); }
     int dup2 (int from, int to)                 { return ::dup2 (from, to); }
     int isatty (int f)                          { return ::isatty (f); }
     int openNull()                              { return ::open ("/dev/null", O_WRONLY); }
     void close (int f)                          { ::close (f); }
     void write (int f, const char* d, size_t n) { juce::ignoreUnused (::write (f, d, n)); }
 }
#endif

juce::StringArray arguments (int argc, char** argv)
{
   #if JUCE_WINDOWS
    // argv is in the old code page there, which loses most letters.
    juce::ignoreUnused (argc, argv);
    return juce::JUCEApplicationBase::getCommandLineParameterArray();
   #else
    juce::StringArray a;
    for (int i = 1; i < argc; ++i) a.add (juce::CharPointer_UTF8 (argv[i]));
    return a;
   #endif
}

void useUtf8()
{
   #if JUCE_WINDOWS
    SetConsoleOutputCP (CP_UTF8);
   #endif
}

bool isTerminal() { return sys::isatty (0) != 0 && sys::isatty (1) != 0; }

void onQuit (void (*handler) (int))
{
    std::signal (SIGINT, handler);
    std::signal (SIGTERM, handler);
   #if JUCE_WINDOWS
    std::signal (SIGBREAK, handler);        // also: the console window was closed
   #else
    std::signal (SIGHUP, handler);
    std::signal (SIGPIPE, SIG_IGN);         // a browser may hang up any time
   #endif
}

Quiet::Quiet()
{
    std::fflush (stderr);
    real = sys::dup (2);
    if (const int sink = sys::openNull(); sink >= 0)
    {
        sys::dup2 (sink, 2);
        sys::close (sink);
    }
}

Quiet::~Quiet()
{
    if (real < 0) return;
    std::fflush (stderr);
    sys::dup2 (real, 2);
    sys::close (real);
}

void Quiet::print (const juce::String& line) const
{
    const auto text = line + "\n";
    sys::write (real, text.toRawUTF8(), text.getNumBytesAsUTF8());
}

} // namespace console
