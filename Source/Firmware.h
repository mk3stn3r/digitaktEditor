/*
    Firmware.h - checking an OS file before it is sent to the instrument.

    Updating an Elektron device is, mechanically, nothing more than sending a
    .syx file to it while it waits in OS UPGRADE mode - the same bulk SysEx
    write this program already does for patterns, which is why `amidi -s` is
    the usual way to do it on Linux. The transport is solved. What is not
    solved, and what this file is for, is knowing that the bytes about to go
    down that wire are the right bytes.

    Three mistakes are worth engineering against, because each of them is made
    by someone who believes they are holding the right file:

      * A corrupted download. A SysEx byte stream has a shape - F0, seven-bit
        data, F7 - and a file that has been through anything text-shaped no
        longer has it. This is the cheapest check and the most valuable.

      * Another device's OS. Every message carries the model it is for in the
        same byte the dump protocol uses. A file whose model does not match
        the instrument on the other end is refused outright: there is no
        reading of that situation where sending it is what the user wanted.

      * A project backup sent as firmware. Both are large .syx files full of
        Elektron messages and the names look alike in a folder. They are told
        apart by their message shape, not their size.

    Everything here only reads bytes. Nothing in this file can send anything.

    A note on what is and is not known: the message framing and the position
    of the model byte are well established - they are the same ones the dump
    code in this project already relies on. The finer structure of an OS file
    is not documented by Elektron, so this does not pretend to parse it. It
    reports what it found and refuses what it is sure about, and the panel
    shows the user the same facts so they can judge the rest themselves.
*/

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dtk::fw
{

/** Elektron's manufacturer id, the three bytes after F0. */
constexpr uint8_t manufacturer[3] = { 0x00, 0x20, 0x3C };

/** Model ids, as used by both the dump protocol and the OS files. */
constexpr int modelDigitakt   = 0x0A;
constexpr int modelDigitaktII = 0x14;

/** A name for a model id, or an empty string when it is not one we know.
    Deliberately short: this is not a catalogue of every Elektron box, only
    of the two this editor can speak to. */
const char* modelName (int modelId);

enum class Verdict
{
    ok,                 // structurally sound and for the right model
    empty,
    notSysEx,           // does not even begin with F0
    malformed,          // a message that never ends, or a stray data byte
    notElektron,        // well-formed SysEx, but not this manufacturer
    mixedModels,        // messages disagree about what they are for
    wrongModel,         // sound, but for a different instrument
    projectDump         // a project or pattern backup, not an OS file
};

struct Report
{
    /** The only field the panel is allowed to act on. False for every
        verdict but `ok`, and false whenever anything was not understood. */
    bool blocked { true };

    Verdict verdict { Verdict::empty };

    /** One line, written for someone who is about to risk their hardware. */
    std::string summary;

    /** Things worth knowing that are not reasons to refuse. The panel shows
        these, and requires an extra confirmation when there are any. */
    std::vector<std::string> warnings;

    size_t bytes { 0 };
    size_t messageCount { 0 };
    size_t largestMessage { 0 };
    size_t smallestMessage { 0 };

    int modelId { -1 };

    /** Where the first structural problem was found, for the message. */
    size_t problemOffset { 0 };

    /** How many messages had the shape of a pattern or project dump. */
    size_t dumpShapedMessages { 0 };

    bool hasWarnings() const { return ! warnings.empty(); }
};

/** Reads the file and decides. `expectedModelId` is the instrument the user
    says is on the other end; pass -1 to skip the model comparison, which the
    panel never does. */
Report inspect (const std::vector<uint8_t>& file, int expectedModelId);

/** Below this a file is too small to be an OS image, and is far more likely
    to be a single dump someone has misnamed. It is a warning rather than a
    refusal, because the number is a judgement and not a documented limit. */
constexpr size_t suspiciouslySmall = 100 * 1024;

/** An OS image arrives as a long run of small fragments. A handful of
    messages means something else is in the file. */
constexpr size_t suspiciouslyFewMessages = 16;

} // namespace dtk::fw
