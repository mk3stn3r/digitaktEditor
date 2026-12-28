#include "Log.h"
#include "AppFolder.h"

#include <csignal>
#include <iostream>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace dtklog
{

namespace
{
    juce::CriticalSection logLock;
    std::unique_ptr<juce::FileOutputStream> stream;
    bool started = false;
    bool inPlugin = false;
    void (*crashHook) () = nullptr;

    juce::File defaultFile()
    {
        return appFolder()
                  .getChildFile (inPlugin ? "digitakt-plugin.log" : "digitakt-editor.log");
    }

   #if ! JUCE_WINDOWS
    const char* signalName (int sig)
    {
        switch (sig)
        {
            case SIGFPE:  return "SIGFPE (integer divide by zero, or overflow - "
                                 "floating point maths does not raise this)";
            case SIGSEGV: return "SIGSEGV (bad memory access)";
            case SIGBUS:  return "SIGBUS (misaligned or invalid memory access)";
            case SIGILL:  return "SIGILL (illegal instruction)";
            case SIGABRT: return "SIGABRT (abort, usually an uncaught exception "
                                 "or a failed assertion)";
            case SIGSYS:  return "SIGSYS (bad system call)";
            default:      return "unknown signal";
        }
    }
   #endif

   #if JUCE_WINDOWS
    void crashHandler (void* exceptionPointers)
    {
        if (crashHook != nullptr) crashHook();
        const auto* e = static_cast<const EXCEPTION_POINTERS*> (exceptionPointers);
        const auto code = e != nullptr && e->ExceptionRecord != nullptr
                        ? (juce::uint32) e->ExceptionRecord->ExceptionCode : 0u;
        backtrace ("CRASH - exception 0x" + juce::String::toHexString ((int) code)
                   + (code == 0xc0000005u ? " (bad memory access)"
                    : code == 0xc0000094u ? " (integer divide by zero)"
                    : code == 0xc00000fdu ? " (stack overflow)" : ""));
        if (stream != nullptr) stream->flush();
    }
   #else
    void crashHandler (void* signumAsPointer)
    {
        // JUCE passes the signal number through as the pointer value, and
        // SIGKILLs the process immediately afterwards - which is why a crash
        // ends with "Killed" rather than a core dump message.
        if (crashHook != nullptr) crashHook();
        const int sig = (int) (juce::pointer_sized_int) signumAsPointer;

        // Deliberately minimal: this runs from a signal handler, so it does as
        // little as possible beyond getting the trace onto disk.
        backtrace ("CRASH - signal " + juce::String (sig) + ": "
                   + juce::String (signalName (sig)));
        if (stream != nullptr) stream->flush();
    }
   #endif
}

juce::File file() { return defaultFile(); }

void setCrashHook (void (*hook) ()) { crashHook = hook; }

void startInPlugin()
{
    inPlugin = true;
    start();
}

void start()
{
    const juce::ScopedLock sl (logLock);
    if (started) return;
    started = true;

    auto f = defaultFile();
    f.getParentDirectory().createDirectory();

    // Keep one previous run, so a crash report is not overwritten by the
    // restart that follows it.
    if (f.existsAsFile())
        f.copyFileTo (f.getSiblingFile (f.getFileNameWithoutExtension() + ".previous.log"));
    f.deleteFile();

    stream = std::make_unique<juce::FileOutputStream> (f);

    if (! inPlugin) juce::SystemStats::setApplicationCrashHandler (crashHandler);

    write ("start", "Digitakt Pattern Editor log");
    write ("start", "time        " + juce::Time::getCurrentTime().toString (true, true));
    write ("start", "os          " + juce::SystemStats::getOperatingSystemName());
    write ("start", "cpu         " + juce::String (juce::SystemStats::getNumCpus())
                                   + " cores, "
                                   + juce::String (juce::SystemStats::getMemorySizeInMegabytes())
                                   + " MB");
    write ("start", "log file    " + f.getFullPathName());
}

void write (const juce::String& category, const juce::String& message)
{
    const auto line = juce::Time::getCurrentTime().toString (false, true, true, true)
                    + "  " + category.paddedRight (' ', 10) + "  " + message;

    const juce::ScopedLock sl (logLock);
    if (stream != nullptr)
    {
        stream->writeText (line + juce::newLine, false, false, nullptr);
        stream->flush();          // a buffered log loses the crash
    }
    if (! inPlugin) std::cerr << line << std::endl;
}

void backtrace (const juce::String& reason)
{
    write ("trace", reason);
    write ("trace", juce::SystemStats::getStackBacktrace());
}

} // namespace dtklog
