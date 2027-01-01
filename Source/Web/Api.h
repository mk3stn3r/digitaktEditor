/*
    Api.h - what the page can ask for and do.

        GET  /             the page
        GET  /state?rev=N  everything on screen; without the pattern when the
                           page already has revision N
        POST /do           one command as JSON: { "do": "trig", "track": 0, ... }
        POST /sample?slot= an audio file for a slot (name in ?name=)
        POST /open?name=   a .json, .syx or .mid file
        GET  /export/wav, /export/mid, /export/syx, /export/json

    All of it runs on the message thread, where the session lives.
*/

#pragma once

#include "../Headless/Session.h"
#include "HttpServer.h"

class Api
{
public:
    explicit Api (Session&);
    HttpResponse handle (const HttpRequest&);

private:
    juce::var state (int knownRevision);
    juce::var patternState();
    void command (const juce::var&);
    HttpResponse upload (const HttpRequest&);
    HttpResponse emulator (const HttpRequest&);
    juce::Array<juce::File> waiting;            // samples for the emulated Digitakt
    EmulatedDigitakt::Picture picture;
    HttpResponse exported (const HttpRequest&);

    Session& session;
    juce::File uploads;
};
