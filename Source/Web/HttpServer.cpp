#include "HttpServer.h"

namespace
{
    const char* reason (int status)
    {
        switch (status)
        {
            case 200: return "OK";          case 400: return "Bad Request";
            case 403: return "Forbidden";   case 404: return "Not Found";
            case 405: return "Method Not Allowed";
            case 413: return "Payload Too Large";
            default:  return "Error";
        }
    }
}

bool HttpServer::start (int port, const juce::String& address, juce::StringArray names)
{
    hostNames = std::move (names);
    portNumber = port;
    if (! listener.createListener (port, address)) return false;
    return startThread();
}

void HttpServer::stop()
{
    signalThreadShouldExit();
    listener.close();
    stopThread (3000);
}

void HttpServer::run()
{
    while (! threadShouldExit())
    {
        std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
        if (client != nullptr) serve (*client);
        else                   wait (5);
    }
}

bool HttpServer::parseHead (const juce::String& head, HttpRequest& r)
{
    const auto lines = juce::StringArray::fromLines (head);
    const auto first = juce::StringArray::fromTokens (lines[0], " ", "");
    if (first.size() != 3 || ! first[2].startsWith ("HTTP/1.") || ! first[1].startsWithChar ('/'))
        return false;

    r.method = first[0];
    r.path = juce::URL::removeEscapeChars (first[1].upToFirstOccurrenceOf ("?", false, false));
    const auto query = first[1].fromFirstOccurrenceOf ("?", false, false);
    for (const auto& part : juce::StringArray::fromTokens (query, "&", ""))
        if (part.isNotEmpty())
            r.query.set (juce::URL::removeEscapeChars (part.upToFirstOccurrenceOf ("=", false, false)),
                         juce::URL::removeEscapeChars (part.fromFirstOccurrenceOf ("=", false, false)));
    for (int i = 1; i < lines.size(); ++i)
        if (lines[i].containsChar (':'))
            r.headers[lines[i].upToFirstOccurrenceOf (":", false, false).trim().toLowerCase()]
                = lines[i].fromFirstOccurrenceOf (":", false, false).trim();
    return true;
}

bool HttpServer::allowed (const HttpRequest& r, const juce::StringArray& names, int port)
{
    auto header = [&r] (const char* name)
    {
        const auto it = r.headers.find (name);
        return it != r.headers.end() ? it->second.toLowerCase() : juce::String();
    };

    // The address the browser used. Another site that points its own name at
    // this machine is refused here.
    const auto host = header ("host");
    bool known = false;
    for (const auto& n : names)
        known = known || host == n.toLowerCase() + ":" + juce::String (port)
                      || (port == 80 && host == n.toLowerCase());
    if (! known) return false;
    if (r.method == "GET") return true;

    // A change must come from our own page. Browsers send Origin with every
    // POST, and no foreign page can add the extra header without asking first.
    const auto origin = header ("origin");
    return (origin.isEmpty() || origin == "http://" + host) && header ("x-digitakt") == "1";
}

void HttpServer::serve (juce::StreamingSocket& s)
{
    juce::MemoryBlock got;
    char chunk[16384];
    int headEnd = -1;
    const auto deadline = juce::Time::getMillisecondCounter() + 5000;

    auto more = [&]
    {
        if (threadShouldExit() || juce::Time::getMillisecondCounter() > deadline + got.getSize() / 100) return false;
        if (s.waitUntilReady (true, 1000) != 1) return false;
        const int n = s.read (chunk, sizeof (chunk), false);
        if (n <= 0) return false;
        got.append (chunk, (size_t) n);
        return true;
    };

    while (headEnd < 0)
    {
        if (got.getSize() > 32768 || ! more()) return;
        const auto* d = static_cast<const char*> (got.getData());
        for (size_t i = 3; i < got.getSize() && headEnd < 0; ++i)
            if (d[i] == '\n' && d[i - 1] == '\r' && d[i - 2] == '\n' && d[i - 3] == '\r') headEnd = (int) i + 1;
    }

    HttpRequest request;
    HttpResponse response;
    const auto head = juce::String::fromUTF8 (static_cast<const char*> (got.getData()), headEnd - 4);

    if (! parseHead (head, request))
        response = HttpResponse::text ("Not HTTP", "text/plain", 400);
    else if (! allowed (request, hostNames, portNumber))
        response = HttpResponse::text ("This page only answers to itself. Use one of the addresses "
                                       "digitakt-web printed when it started.", "text/plain", 403);
    else if (request.method != "GET" && request.method != "POST")
        response = HttpResponse::text ("GET or POST", "text/plain", 405);
    else
    {
        const auto length = request.headers["content-length"].getLargeIntValue();
        if (length < 0 || length > maxBody)
            response = HttpResponse::text ("Too large", "text/plain", 413);
        else
        {
            while ((juce::int64) got.getSize() - headEnd < length) if (! more()) return;
            request.body.append (static_cast<const char*> (got.getData()) + headEnd, (size_t) length);
            response = handler (request);
        }
    }

    juce::String out;
    out << "HTTP/1.1 " << response.status << " " << reason (response.status) << "\r\n"
        << "Content-Type: " << response.type << "\r\n"
        << "Content-Length: " << (juce::int64) response.body.getSize() << "\r\n"
        << "Cache-Control: no-store\r\n"
        << "X-Content-Type-Options: nosniff\r\n"
        << "X-Frame-Options: DENY\r\n"
        << "Content-Security-Policy: default-src 'self' 'unsafe-inline'; img-src 'self' data:; frame-ancestors 'none'\r\n"
        << "Connection: close\r\n";
    if (response.fileName.isNotEmpty())
        out << "Content-Disposition: attachment; filename=\""
            << juce::File::createLegalFileName (response.fileName).removeCharacters ("\"\r\n") << "\"\r\n";
    out << "\r\n";

    juce::MemoryBlock all (out.toRawUTF8(), out.getNumBytesAsUTF8());
    all.append (response.body.getData(), response.body.getSize());
    const auto* data = static_cast<const char*> (all.getData());
    for (size_t sent = 0; sent < all.getSize();)
    {
        const int n = s.write (data + sent, (int) juce::jmin ((size_t) 65536, all.getSize() - sent));
        if (n <= 0) return;
        sent += (size_t) n;
    }
}
