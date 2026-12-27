#include "Firmware.h"

#include <algorithm>

namespace dtk::fw
{

const char* modelName (int modelId)
{
    switch (modelId)
    {
        case modelDigitakt:   return "Digitakt";
        case modelDigitaktII: return "Digitakt II";
        default: break;
    }
    return "";
}

namespace
{
    std::string hexByte (int v)
    {
        static const char* digits = "0123456789ABCDEF";
        std::string s = "0x";
        s += digits[(v >> 4) & 0x0f];
        s += digits[v & 0x0f];
        return s;
    }

    std::string describeModel (int modelId)
    {
        const std::string name = modelName (modelId);
        return name.empty() ? ("an unrecognised model, " + hexByte (modelId))
                            : (name + " (" + hexByte (modelId) + ")");
    }

    /** The dump protocol's header, which this project already relies on:

            F0 00 20 3C <model> 00 <type> 01 01 <index>

        An OS file carries its own payload after the model byte and does not
        hold to this shape, so counting the messages that do is a reliable
        way to notice that someone has reached for a project backup. */
    bool looksLikeDumpMessage (const std::vector<uint8_t>& f, size_t start, size_t length)
    {
        if (length < 10) return false;
        return f[start + 5] == 0x00 && f[start + 7] == 0x01 && f[start + 8] == 0x01;
    }
}

Report inspect (const std::vector<uint8_t>& file, int expectedModelId)
{
    Report r;
    r.bytes = file.size();

    if (file.empty())
    {
        r.verdict = Verdict::empty;
        r.summary = "The file is empty.";
        return r;
    }

    if (file[0] != 0xF0)
    {
        r.verdict = Verdict::notSysEx;
        r.summary = "This is not a SysEx file - it does not begin with F0. "
                    "An Elektron OS update is a .syx file; a .zip from the "
                    "website has to be unpacked first.";
        return r;
    }

    size_t at = 0;
    int model = -1;
    bool mixed = false;

    while (at < file.size())
    {
        if (file[at] != 0xF0)
        {
            r.verdict = Verdict::malformed;
            r.problemOffset = at;
            r.summary = "There is a byte between messages that should not be "
                        "there, at offset " + std::to_string (at)
                      + ". The file is damaged - download it again.";
            return r;
        }

        const size_t start = at;
        size_t end = start + 1;

        // Every byte of a SysEx message's body has its high bit clear. A file
        // that has been through a text editor, an FTP in ASCII mode or a
        // broken unzip will fail here, which is exactly what should happen
        // before any of it reaches the instrument.
        while (end < file.size() && file[end] != 0xF7)
        {
            if (file[end] & 0x80)
            {
                r.verdict = Verdict::malformed;
                r.problemOffset = end;
                r.summary = "Byte " + std::to_string (end) + " is "
                          + hexByte (file[end])
                          + ", which cannot appear inside a SysEx message. "
                            "The file is damaged - download it again and do "
                            "not let anything edit it on the way.";
                return r;
            }
            ++end;
        }

        if (end >= file.size())
        {
            r.verdict = Verdict::malformed;
            r.problemOffset = start;
            r.summary = "The last message is never closed - the file is "
                        "truncated. A partly downloaded OS file must not be "
                        "sent.";
            return r;
        }

        const size_t length = end - start + 1;      // inclusive of F0 and F7

        if (length < 6)
        {
            r.verdict = Verdict::malformed;
            r.problemOffset = start;
            r.summary = "A message at offset " + std::to_string (start)
                      + " is too short to carry a manufacturer id.";
            return r;
        }

        if (file[start + 1] != manufacturer[0]
            || file[start + 2] != manufacturer[1]
            || file[start + 3] != manufacturer[2])
        {
            r.verdict = Verdict::notElektron;
            r.problemOffset = start;
            r.summary = "This is a SysEx file, but not an Elektron one - the "
                        "message at offset " + std::to_string (start)
                      + " carries a different manufacturer. Sending it to the "
                        "instrument would achieve nothing at best.";
            return r;
        }

        const int thisModel = file[start + 4];
        if (model < 0) model = thisModel;
        else if (thisModel != model) mixed = true;

        if (looksLikeDumpMessage (file, start, length)) ++r.dumpShapedMessages;

        ++r.messageCount;
        r.largestMessage = std::max (r.largestMessage, length);
        r.smallestMessage = r.smallestMessage == 0
            ? length : std::min (r.smallestMessage, length);

        at = end + 1;
    }

    r.modelId = model;

    if (mixed)
    {
        r.verdict = Verdict::mixedModels;
        r.summary = "The messages in this file do not agree about which "
                    "instrument they are for. That is not an OS update.";
        return r;
    }

    // A project backup and an OS image are both large files full of Elektron
    // messages for the same model. Their message shape is what separates
    // them, so this is checked before the model comparison - being told the
    // file is for the right device is misleading when it is not an OS file.
    if (r.messageCount > 0
        && r.dumpShapedMessages * 10 >= r.messageCount * 9)
    {
        r.verdict = Verdict::projectDump;
        r.summary = "This looks like a project or pattern backup, not an OS "
                    "update: " + std::to_string (r.dumpShapedMessages) + " of "
                  + std::to_string (r.messageCount) + " messages have the "
                    "shape of a dump. Use Receive or Download for those.";
        return r;
    }

    if (expectedModelId >= 0 && model != expectedModelId)
    {
        r.verdict = Verdict::wrongModel;
        r.summary = "This file is for " + describeModel (model)
                  + ", but the target is " + describeModel (expectedModelId)
                  + ". Sending another instrument's OS is how a device is "
                    "bricked.";
        return r;
    }

    r.verdict = Verdict::ok;
    r.blocked = false;
    r.summary = "A well-formed Elektron SysEx file for "
              + describeModel (model) + ": "
              + std::to_string (r.messageCount) + " messages, "
              + std::to_string (r.bytes) + " bytes.";

    // Everything below is a reason to look twice, not a reason to refuse.
    if (r.bytes < suspiciouslySmall)
        r.warnings.push_back (
            "At " + std::to_string (r.bytes) + " bytes this is small for an "
            "OS image. Check it is the OS file and not a sound pack or a "
            "single dump.");

    if (r.messageCount < suspiciouslyFewMessages)
        r.warnings.push_back (
            "An OS image normally arrives as a long run of small fragments; "
            "this has only " + std::to_string (r.messageCount) + ". Check "
            "what you have.");

    if (r.dumpShapedMessages > 0)
        r.warnings.push_back (
            std::to_string (r.dumpShapedMessages) + " message(s) have the "
            "shape of a pattern dump. That is unusual in an OS file.");

    if (modelName (model)[0] == '\0')
        r.warnings.push_back (
            "The model byte " + hexByte (model) + " is not one this editor "
            "knows, so it could not be checked against your instrument.");

    return r;
}

} // namespace dtk::fw
