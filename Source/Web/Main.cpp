/*
    digitakt-web - the pattern editor with its interface in a browser.
    The sound comes from the machine this runs on.
*/

#include <atomic>
#include <iostream>
#include <vector>

#include "../Headless/Console.h"
#include "../Log.h"
#include "Api.h"

namespace
{
    std::atomic<bool> quitRequested { false };
    void onSignal (int) { quitRequested.store (true); }

    void usage()
    {
        std::cout <<
            "digitakt-web " DTK_VERSION " - Digitakt Pattern Editor in the browser\n\n"
            "  digitakt-web [pattern.json | pattern.syx | 1-99] [options]\n\n"
            "  --port N    default 8052\n"
            "  --lan       also reachable from other devices on your network, such as a\n"
            "              tablet. There is no password: use it only where you trust everyone.\n"
            "  --open      open the page in the default browser\n"
            "  --digitakt-os FILE\n"
            "              the OS for the emulated Digitakt, from elektron.se; then ends\n"
            "  --version, --help\n";
    }
}

int main (int argc, char** argv)
{
    int port = 8052;
    bool lan = false, openPage = false;
    juce::String pattern;
    console::useUtf8();
    const auto args = console::arguments (argc, argv);
    for (int i = 0; i < args.size(); ++i)
    {
        const auto a = args[i];
        if (a == "--help" || a == "-h") { usage(); return 0; }
        if (a == "--version") { std::cout << DTK_VERSION "\n"; return 0; }
        if (a == "--digitakt-os" && i + 1 < args.size()) return console::addDigitaktOs (args[i + 1]);
        if (a == "--lan") lan = true;
        else if (a == "--open") openPage = true;
        else if (a == "--port" && i + 1 < args.size()) port = args[++i].getIntValue();
        else if (a.startsWith ("-")) { std::cerr << "Unknown option " << a << "\n\n"; usage(); return 2; }
        else pattern = a;
    }
    if (port < 1 || port > 65535) { std::cerr << "The port must be 1 to 65535.\n"; return 2; }

    console::onQuit (onSignal);

    const juce::ScopedJuceInitialiser_GUI juceUp;       // the message loop, no GUI
    dtklog::start();

    Session session;
    session.openAudio();
    session.refreshPorts();
    if (pattern.isNotEmpty())
    {
        if (pattern.containsOnly ("0123456789")) session.selectNumber (pattern.getIntValue());
        else session.open (juce::File::getCurrentWorkingDirectory().getChildFile (pattern));
    }
    if (session.audioError.isNotEmpty())
        session.say ("No audio output: " + session.audioError + ". Editing works without it.", true);

    Api api (session);

    // Requests arrive on the server's thread, the session belongs to this one.
    struct Waiting
    {
        explicit Waiting (const HttpRequest& r) : request (r) {}
        const HttpRequest& request;
        HttpResponse response;
        juce::WaitableEvent done;
    };
    juce::CriticalSection lock;
    std::vector<Waiting*> queue;
    std::atomic<bool> closing { false };
    auto answer = [&]
    {
        std::vector<Waiting*> now;
        {
            const juce::ScopedLock sl (lock);
            now.swap (queue);
        }
        for (auto* w : now)
        {
            w->response = api.handle (w->request);
            w->done.signal();
        }
    };

    HttpServer server ([&] (const HttpRequest& r)
    {
        Waiting w (r);
        {
            const juce::ScopedLock sl (lock);
            if (closing.load()) return HttpResponse::text ("Closing", "text/plain", 400);
            queue.push_back (&w);
        }
        juce::MessageManager::callAsync (answer);
        w.done.wait (-1);
        return std::move (w.response);
    });

    juce::StringArray names { "localhost", "127.0.0.1" }, urls;
    if (lan)
    {
        for (const auto& a : juce::IPAddress::getAllAddresses())
            if (! a.isIPv6 && a != juce::IPAddress::local()) names.addIfNotAlreadyThere (a.toString());
        names.add (juce::SystemStats::getComputerName());
        names.add (juce::SystemStats::getComputerName() + ".local");
    }
    if (! server.start (port, lan ? juce::String() : juce::String ("127.0.0.1"), names))
    {
        std::cerr << "Port " << port << " is in use. Choose another with --port.\n";
        return 1;
    }
    const auto url = "http://localhost:" + juce::String (port);
    std::cout << "Digitakt Pattern Editor: " << url << "\n";
    for (int i = 2; i < names.size(); ++i)
        std::cout << "                    or: http://" << names[i] << ":" << port << "\n";
    std::cout << "Audio: " << session.audioDescription() << "\nCtrl+C stops it." << std::endl;
    if (openPage) juce::Process::openDocument (url, {});

    // The loop sleeps until a request or this timer wakes it.
    struct Regular : juce::Timer
    {
        explicit Regular (Session& s) : session (s) { startTimer (100); }
        void timerCallback() override
        {
            if (quitRequested.load()) { stopTimer(); juce::MessageManager::getInstance()->stopDispatchLoop(); return; }
            session.engine.takeWrapped();
            session.stopEmulatorIfAlone();
            if (++ticks % 20 == 0) session.refreshPorts();
        }
        Session& session;
        int ticks = 0;
    };
    {
        Regular regular (session);
        juce::MessageManager::getInstance()->runDispatchLoop();
    }

    {
        const juce::ScopedLock sl (lock);
        closing.store (true);
        for (auto* w : queue) { w->response = HttpResponse::text ("Closing", "text/plain", 400); w->done.signal(); }
        queue.clear();
    }
    server.stop();

    // Nobody is there to ask, so unsaved work is kept rather than lost.
    if (const auto unsaved = session.unsavedNumbers(); ! unsaved.isEmpty())
    {
        const auto folder = Session::folder().getChildFile ("Unsaved "
            + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"));
        folder.createDirectory();
        for (const auto& n : unsaved)
        {
            session.selectNumber (n.getIntValue());
            const auto data = session.serialised (true);
            folder.getChildFile ("pattern-" + n + ".json").replaceWithData (data.getData(), data.getSize());
        }
        std::cout << "\nUnsaved patterns were kept in " << folder.getFullPathName() << std::endl;
    }
    return 0;
}
