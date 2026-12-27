/*
    HttpServer.h - just enough HTTP for one page and its commands.

    One thread accepts and answers, one request per connection. That is plenty
    for a page that asks a few times a second, and it keeps the server free of
    the state a persistent connection would need.

    A web server on your own machine can be reached by every page your browser
    has open. So requests are only answered when they are addressed to this
    machine by a name it goes by, and changes only when they come from the page
    itself (see `allowed`).
*/

#pragma once

#include <functional>
#include <map>

#include <juce_core/juce_core.h>

struct HttpRequest
{
    juce::String method, path;
    juce::StringPairArray query;
    std::map<juce::String, juce::String> headers;       // names in lower case
    juce::MemoryBlock body;
};

struct HttpResponse
{
    int status { 200 };
    juce::String type { "application/json" };
    juce::MemoryBlock body;
    juce::String fileName;                              // offered as a download

    static HttpResponse text (const juce::String& s, const juce::String& type = "application/json", int status = 200)
    {
        HttpResponse r;
        r.status = status;
        r.type = type;
        r.body.append (s.toRawUTF8(), s.getNumBytesAsUTF8());
        return r;
    }
};

class HttpServer : private juce::Thread
{
public:
    using Handler = std::function<HttpResponse (const HttpRequest&)>;     // on the server's thread

    explicit HttpServer (Handler h) : juce::Thread ("web server"), handler (std::move (h)) {}
    ~HttpServer() override { stop(); }

    /** `address` empty listens on every interface. `names` are the host names
        and addresses the page may be reached under. */
    bool start (int port, const juce::String& address, juce::StringArray names);
    void stop();

    /** Decides on the headers alone whether a request is answered. */
    static bool allowed (const HttpRequest&, const juce::StringArray& names, int port);
    static bool parseHead (const juce::String& head, HttpRequest&);

    static constexpr int maxBody = 64 * 1024 * 1024;

private:
    void run() override;
    void serve (juce::StreamingSocket&);

    Handler handler;
    juce::StreamingSocket listener;
    juce::StringArray hostNames;
    int portNumber = 0;
};
