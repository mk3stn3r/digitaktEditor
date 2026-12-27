/*  Tests for the firmware file check.

    This is the one piece of the program whose failure mode is a brick, so
    the tests are written from the other direction: not "does it accept a
    good file" but "does it refuse every bad one I can build". Each case here
    is a mistake someone could really make while holding what they believe is
    the right file.

    Note what is not claimed. There is no genuine Elektron OS image in this
    repository to test against, so these fixtures are built to the documented
    message framing - F0, the manufacturer, the model byte, seven-bit data,
    F7 - and not to the undocumented internals of a real image. The check is
    written to match: it refuses what it is certain about and reports the
    rest for a human to judge.
*/

#include "Firmware.h"

#include <iostream>
#include <string>

using namespace dtk::fw;

static int failures = 0, checks = 0;

static void check (bool ok, const std::string& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

/** A plausible OS fragment: the framing we know, a payload we do not. */
static void appendFirmwareMessage (std::vector<uint8_t>& out, int model,
                                   int index, int payload = 40)
{
    out.push_back (0xF0);
    out.push_back (0x00); out.push_back (0x20); out.push_back (0x3C);
    out.push_back ((uint8_t) model);
    out.push_back (0x62);                       // not the dump protocol's 0x00
    out.push_back ((uint8_t) (index & 0x7F));
    for (int i = 0; i < payload; ++i)
        out.push_back ((uint8_t) ((index * 7 + i) & 0x7F));
    out.push_back (0xF7);
}

/** A message shaped like the dump protocol: F0 00 20 3C m 00 t 01 01 i ... */
static void appendDumpMessage (std::vector<uint8_t>& out, int model, int index)
{
    out.push_back (0xF0);
    out.push_back (0x00); out.push_back (0x20); out.push_back (0x3C);
    out.push_back ((uint8_t) model);
    out.push_back (0x00);
    out.push_back (0x01);                       // type
    out.push_back (0x01); out.push_back (0x01);
    out.push_back ((uint8_t) (index & 0x7F));
    for (int i = 0; i < 40; ++i) out.push_back ((uint8_t) (i & 0x7F));
    out.push_back (0xF7);
}

static std::vector<uint8_t> buildFirmware (int model, int messages,
                                           int payload = 400)
{
    std::vector<uint8_t> f;
    for (int i = 0; i < messages; ++i)
        appendFirmwareMessage (f, model, i, payload);
    return f;
}

int main()
{
    std::cout << "\n== a file that should pass ==\n";
    {
        const auto f = buildFirmware (modelDigitakt, 400);
        const auto r = inspect (f, modelDigitakt);

        check (! r.blocked, "a well-formed file for the right model is allowed");
        check (r.verdict == Verdict::ok, "and the verdict says so");
        check (r.messageCount == 400, "with every message counted");
        check (r.modelId == modelDigitakt, "and the model read off the file");
        check (r.bytes == f.size(), "the size is reported as it is");
        check (! r.hasWarnings(), "and a normal-looking file raises nothing");
    }

    std::cout << "\n== damaged files ==\n";
    {
        // The one that matters most: a byte with its high bit set cannot be
        // inside a SysEx message, and a file that has been mangled by
        // anything text-shaped will have one.
        auto f = buildFirmware (modelDigitakt, 100);
        f[5000] = 0x9B;
        const auto r = inspect (f, modelDigitakt);

        check (r.blocked, "a stray high byte blocks the file");
        check (r.verdict == Verdict::malformed, "as malformed");
        check (r.problemOffset == 5000, "and the offset is named");
        check (r.summary.find ("5000") != std::string::npos,
               "so the message tells the user where to look");
    }

    {
        // A download that stopped early. Sending half an OS is the worst
        // possible outcome, so a missing F7 at the end has to be caught.
        auto f = buildFirmware (modelDigitakt, 100);
        f.resize (f.size() - 30);
        const auto r = inspect (f, modelDigitakt);

        check (r.blocked && r.verdict == Verdict::malformed,
               "a truncated file is blocked");
        check (r.summary.find ("truncated") != std::string::npos,
               "and is described as truncated, not as something vaguer");
    }

    {
        // The byte has to land on a message boundary to be rubbish: inside
        // a message, 0x41 is perfectly legal data. With a 400-byte payload a
        // message is F0 + 3 manufacturer + model + 0x62 + index + 400 + F7.
        const size_t messageLength = 1 + 3 + 1 + 1 + 1 + 400 + 1;
        auto f = buildFirmware (modelDigitakt, 50);
        check (f[messageLength] == 0xF0, "the second message starts where expected");

        f.insert (f.begin() + (long) messageLength, 0x41);
        const auto r = inspect (f, modelDigitakt);
        check (r.blocked, "rubbish between messages is blocked");
        check (r.problemOffset == messageLength, "at the offset it was put");

        // And the same byte inside a message is not a problem, because it is
        // not one: refusing it would reject good files.
        auto inside = buildFirmware (modelDigitakt, 50);
        inside[400] = 0x41;
        check (! inspect (inside, modelDigitakt).blocked,
               "while a legal data byte inside a message is left alone");
    }

    {
        const std::vector<uint8_t> text { 'P', 'K', 0x03, 0x04, 'x', 'y' };
        const auto r = inspect (text, modelDigitakt);
        check (r.blocked && r.verdict == Verdict::notSysEx,
               "a zip file is refused as not being SysEx at all");
        check (r.summary.find ("unpack") != std::string::npos,
               "with the obvious next step spelled out");
    }

    {
        const auto r = inspect ({}, modelDigitakt);
        check (r.blocked && r.verdict == Verdict::empty, "an empty file is blocked");
    }

    {
        // F0 with nothing after it.
        const std::vector<uint8_t> stub { 0xF0 };
        const auto r = inspect (stub, modelDigitakt);
        check (r.blocked, "a file that is only an opening byte is blocked");
    }

    std::cout << "\n== the wrong file, intact ==\n";
    {
        // Another manufacturer's SysEx: well-formed, utterly wrong.
        std::vector<uint8_t> f;
        f.push_back (0xF0); f.push_back (0x43); f.push_back (0x00);
        f.push_back (0x01); f.push_back (0x02); f.push_back (0x03);
        f.push_back (0xF7);
        const auto r = inspect (f, modelDigitakt);

        check (r.blocked && r.verdict == Verdict::notElektron,
               "another manufacturer's file is blocked");
    }

    {
        // The dangerous one: a real, valid OS image for a different Elektron.
        const auto f = buildFirmware (modelDigitaktII, 400);
        const auto r = inspect (f, modelDigitakt);

        check (r.blocked, "a Digitakt II image is blocked on a Digitakt");
        check (r.verdict == Verdict::wrongModel, "as the wrong model");
        check (r.summary.find ("Digitakt II") != std::string::npos
               && r.summary.find ("bricked") != std::string::npos,
               "naming both instruments and what is at stake");

        // And the same file is fine when the target really is a II.
        const auto ok = inspect (f, modelDigitaktII);
        check (! ok.blocked, "while on a Digitakt II the same file is allowed");
    }

    {
        // An unknown model is still a mismatch: the only thing that passes
        // is the model the instrument on the other end actually is.
        const auto f = buildFirmware (0x2B, 400);
        const auto r = inspect (f, modelDigitakt);
        check (r.blocked && r.verdict == Verdict::wrongModel,
               "an unknown model is blocked against a known target");
        check (r.summary.find ("0x2B") != std::string::npos,
               "and the byte is shown so the user can look it up");

        // With no target named it is allowed, but says it could not check.
        const auto loose = inspect (f, -1);
        check (! loose.blocked, "with no target given it is not blocked");
        check (loose.hasWarnings(), "but it warns that the model is unknown");
    }

    {
        std::vector<uint8_t> f;
        for (int i = 0; i < 50; ++i) appendFirmwareMessage (f, modelDigitakt, i);
        for (int i = 0; i < 50; ++i) appendFirmwareMessage (f, modelDigitaktII, i);
        const auto r = inspect (f, modelDigitakt);
        check (r.blocked && r.verdict == Verdict::mixedModels,
               "a file whose messages disagree about the model is blocked");
    }

    std::cout << "\n== a project backup by mistake ==\n";
    {
        // Same manufacturer, same model, same sort of size, completely the
        // wrong thing to send to a device waiting for an OS.
        std::vector<uint8_t> f;
        for (int i = 0; i < 300; ++i) appendDumpMessage (f, modelDigitakt, i);
        const auto r = inspect (f, modelDigitakt);

        check (r.blocked, "a project backup is blocked");
        check (r.verdict == Verdict::projectDump, "and recognised for what it is");
        check (r.dumpShapedMessages == 300, "with every dump message counted");
        check (r.summary.find ("Receive") != std::string::npos,
               "and the user is pointed at the feature they wanted");
    }

    {
        // A mostly-firmware file with a few dump-shaped messages is not a
        // backup; it is allowed, and the oddity is reported.
        std::vector<uint8_t> f;
        for (int i = 0; i < 200; ++i) appendFirmwareMessage (f, modelDigitakt, i, 400);
        for (int i = 0; i < 5; ++i) appendDumpMessage (f, modelDigitakt, i);
        const auto r = inspect (f, modelDigitakt);

        check (! r.blocked, "a few dump-shaped messages do not block a file");
        check (r.dumpShapedMessages == 5, "they are counted");
        check (r.hasWarnings(), "and mentioned");
    }

    std::cout << "\n== things worth a second look ==\n";
    {
        const auto f = buildFirmware (modelDigitakt, 20, 40);
        const auto r = inspect (f, modelDigitakt);
        check (! r.blocked, "a small file is allowed");
        check (r.hasWarnings(), "but warns that it is small for an OS image");

        bool mentionsSize = false;
        for (const auto& w : r.warnings)
            if (w.find ("small") != std::string::npos) mentionsSize = true;
        check (mentionsSize, "and says so in those words");
    }

    {
        const auto f = buildFirmware (modelDigitakt, 4, 40);
        const auto r = inspect (f, modelDigitakt);
        bool mentionsCount = false;
        for (const auto& w : r.warnings)
            if (w.find ("fragments") != std::string::npos) mentionsCount = true;
        check (mentionsCount, "a file with very few messages is flagged");
    }

    std::cout << "\n== the report itself ==\n";
    {
        const auto f = buildFirmware (modelDigitakt, 10, 100);
        const auto r = inspect (f, modelDigitakt);
        check (r.largestMessage == r.smallestMessage,
               "equal messages give equal largest and smallest");
        check (r.largestMessage == 108,
               "and the length counts F0 and F7 as part of the message");

        check (std::string (modelName (modelDigitakt)) == "Digitakt",
               "the model names read the way a person would write them");
        check (std::string (modelName (0x7F)).empty(),
               "and an unknown model has no invented name");
    }

    {
        // Every refusal has to say something. A blocked file with an empty
        // summary would leave the panel showing a bare "no".
        const std::vector<std::vector<uint8_t>> bad =
        {
            {}, { 'x' }, { 0xF0 }, { 0xF0, 0x43, 0x01, 0xF7 },
        };
        bool allExplained = true;
        for (const auto& f : bad)
        {
            const auto r = inspect (f, modelDigitakt);
            if (r.blocked && r.summary.empty()) allExplained = false;
        }
        check (allExplained, "every refusal comes with a reason");
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
