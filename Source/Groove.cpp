#include "Groove.h"

#include <cstdlib>
#include <numeric>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <random>
#include <sstream>

namespace dtk
{

/** Exactly equal, on purpose: is it still the untouched default? */
static bool same (double a, double b) { return std::equal_to<double>() (a, b); }

//==============================================================================
const char* cutGroupName (CutGroup g)
{
    switch (g)
    {
        case CutGroup::off:    return "off";
        case CutGroup::own:    return "own";
        case CutGroup::group1: return "1";
        case CutGroup::group2: return "2";
        case CutGroup::group3: return "3";
        case CutGroup::group4: return "4";
    }
    return "own";
}

//==============================================================================
void Groove::Track::setProbability (int step, double p)
{
    if (step < 0 || step >= maxSteps) return;
    if ((int) probability.size() <= step)
        probability.resize ((size_t) step + 1, 1.0);
    probability[(size_t) step] = clampProbability (p);
}

bool Groove::Track::isDefault() const
{
    if (swingOverride.has_value()) return false;
    if (length != 0) return false;
    if (! same (timingShiftMs, 0.0)) return false;
    if (cutGroup != CutGroup::own) return false;
    for (double p : probability)
        if (p < 1.0) return false;
    return true;
}

bool Groove::isDefault() const
{
    if (! same (swing, straightSwing)) return false;
    if (restart != 0 || perTrack) return false;
    for (const auto& t : tracks)
        if (! t.isDefault()) return false;
    return true;
}

//==============================================================================
int Groove::stepFor (const Groove& g, int track, int patternStep, int64_t sinceStart,
                     int patternLength)
{
    if (track < 0 || track >= maxTracks) return patternStep;
    return stepFor (g.tracks[(size_t) track].length, g.restart, patternStep, sinceStart, patternLength);
}

int Groove::stepFor (int length, int restart, int patternStep, int64_t sinceStart, int patternLength)
{
    if (length <= 0)
    {
        if (restart <= 0 || patternLength <= 0) return patternStep;
        length = patternLength;
    }
    return (int) ((restart > 0 ? sinceStart % restart : sinceStart) % length);
}

int Groove::trackLength (int track, int patternLength) const
{
    if (track < 0 || track >= maxTracks) return patternLength;
    const int length = tracks[(size_t) track].length;
    return length > 0 ? length : patternLength;
}

bool Groove::anyTrackLengths() const
{
    for (const auto& t : tracks) if (t.length > 0) return true;
    return false;
}

int Groove::passesUntilAligned (int patternLength, int limit) const
{
    const int64_t pattern = std::max (1, patternLength);
    int64_t steps = pattern;
    for (const auto& t : tracks)
    {
        if (t.length <= 0) continue;
        steps = std::lcm (steps, (int64_t) t.length);
        if (steps / pattern > limit) { steps = 0; break; }
    }
    // Starting over cuts that short, unless it comes after whole rounds only.
    // It has to meet the end of a pass as well.
    if (restart > 0)
    {
        const int64_t again = std::lcm (pattern, (int64_t) restart);
        if (steps == 0 || again % steps != 0) steps = again;
        if (steps / pattern > limit) return 0;
    }
    if (steps == 0) return 0;
    return (int) (steps / pattern);
}

//==============================================================================
double Groove::effectiveSwing (const Groove& g, int trackIndex)
{
    if (trackIndex < 0 || trackIndex >= maxTracks) return clampSwing (g.swing);
    const auto& t = g.tracks[(size_t) trackIndex];
    return clampSwing (t.swingOverride.value_or (g.swing));
}

double Groove::delayFor (double swing, double shiftMs, int stepIndex,
                         double stepDurationSeconds)
{
    if (stepDurationSeconds <= 0.0) return 0.0;

    double delay = clampShift (shiftMs) / 1000.0;

    // Swing delays the off-beats only. 50 is straight; 75 pushes an odd step
    // halfway to the next one, which is the usual maximum.
    if ((stepIndex % 2) == 1)
        delay += (clampSwing (swing) - straightSwing) / 50.0 * stepDurationSeconds;

    // Never let an event cross into the following step.
    const double ceiling = stepDurationSeconds * 0.9;
    return delay < ceiling ? delay : ceiling;
}

double Groove::trackDelay (const Groove& g, int trackIndex, int stepIndex,
                           double stepDurationSeconds)
{
    if (trackIndex < 0 || trackIndex >= maxTracks) return 0.0;

    const auto& t = g.tracks[(size_t) trackIndex];
    return delayFor (effectiveSwing (g, trackIndex), t.timingShiftMs,
                     stepIndex, stepDurationSeconds);
}

//==============================================================================
ProbabilityRolls::ProbabilityRolls (const Groove& g, int numTracks, int numSteps,
                                    uint64_t seed, int64_t firstStep)
{
    std::mt19937_64 rng (seed != 0 ? seed : std::random_device {}());
    std::uniform_real_distribution<double> dist (0.0, 1.0);

    const int tracks = std::min (numTracks, Groove::maxTracks);
    const int steps = std::min (numSteps, Groove::maxSteps);

    for (int t = 0; t < tracks; ++t)
    {
        for (int s = 0; s < steps; ++s)
        {
            // By position in time, not by the track's own step: a short track
            // comes round several times and has to be rolled each time.
            const double p = g.tracks[(size_t) t].probabilityAt (
                Groove::stepFor (g, t, s, firstStep + s, numSteps));
            // p >= 1 short-circuits, so a pattern with no probability set
            // consumes no randomness and always fires.
            decisions[(size_t) t][(size_t) s] = (p >= 1.0) || (dist (rng) < p);
        }
    }
}

bool ProbabilityRolls::fires (int track, int step) const
{
    if (track < 0 || track >= Groove::maxTracks) return true;
    if (step < 0 || step >= Groove::maxSteps) return true;
    return decisions[(size_t) track][(size_t) step];
}

//==============================================================================
std::string Groove::sidecarPathFor (const std::string& patternPath)
{
    return patternPath + ".groove";
}

namespace
{
    std::string trim (const std::string& s)
    {
        const auto first = s.find_first_not_of (" \t\r\n");
        if (first == std::string::npos) return {};
        const auto last = s.find_last_not_of (" \t\r\n");
        return s.substr (first, last - first + 1);
    }

    std::string number (double v)
    {
        // Short, round-trippable, and no trailing ".000000".
        char buf[64];
        std::snprintf (buf, sizeof (buf), "%.6g", v);
        return buf;
    }
}

std::string Groove::serialise() const
{
    std::ostringstream out;
    out << "# digitakt-editor groove sidecar v1\n"
        << "# Editor-only timing and probability. The .syx beside this file is\n"
        << "# untouched by it, and the instrument does not receive these values\n"
        << "# as pattern data - they shape local playback and what Drive sends.\n"
        << "# Only track lengths and the restart are in the .syx as well.\n"
        << "swing=" << number (clampSwing (swing)) << "\n";
    if (restart > 0) out << "restart=" << restart << "\n";
    if (perTrack)    out << "perTrack=1\n";

    for (int i = 0; i < maxTracks; ++i)
    {
        const auto& t = tracks[(size_t) i];
        if (t.isDefault()) continue;        // keep the file to what was set

        const std::string prefix = "track." + std::to_string (i) + ".";

        if (t.swingOverride.has_value())
            out << prefix << "swing=" << number (clampSwing (*t.swingOverride)) << "\n";

        if (t.length > 0)
            out << prefix << "length=" << t.length << "\n";

        if (! same (t.timingShiftMs, 0.0))
            out << prefix << "shiftMs=" << number (clampShift (t.timingShiftMs)) << "\n";

        if (t.cutGroup != CutGroup::own)
            out << prefix << "cut=" << cutGroupName (t.cutGroup) << "\n";

        // Only emit as far as the last non-default entry.
        int lastSet = -1;
        for (int s = 0; s < (int) t.probability.size(); ++s)
            if (t.probability[(size_t) s] < 1.0) lastSet = s;

        if (lastSet >= 0)
        {
            out << prefix << "prob=";
            for (int s = 0; s <= lastSet; ++s)
            {
                if (s > 0) out << ",";
                out << number (t.probabilityAt (s));
            }
            out << "\n";
        }
    }
    return out.str();
}

bool Groove::parse (const std::string& text, Groove& out)
{
    out = Groove {};

    bool sawHeader = false;
    std::istringstream in (text);
    std::string line;

    while (std::getline (in, line))
    {
        line = trim (line);
        if (line.empty()) continue;

        if (line[0] == '#')
        {
            if (line.find ("digitakt-editor groove sidecar") != std::string::npos)
                sawHeader = true;
            continue;
        }

        const auto eq = line.find ('=');
        if (eq == std::string::npos) continue;

        const std::string key = trim (line.substr (0, eq));
        const std::string value = trim (line.substr (eq + 1));
        if (key.empty()) continue;

        if (key == "swing")
        {
            out.swing = clampSwing (std::strtod (value.c_str(), nullptr));
            continue;
        }

        if (key == "restart")  { out.restart = std::clamp (std::atoi (value.c_str()), 0, maxRestart); continue; }
        if (key == "perTrack") { out.perTrack = value == "1"; continue; }

        if (key.rfind ("track.", 0) != 0) continue;    // unknown key: ignore

        const auto firstDot = key.find ('.', 6);
        if (firstDot == std::string::npos) continue;

        const int index = std::atoi (key.substr (6, firstDot - 6).c_str());
        if (index < 0 || index >= maxTracks) continue;

        const std::string field = key.substr (firstDot + 1);
        auto& track = out.tracks[(size_t) index];

        if (field == "swing")
        {
            track.swingOverride = clampSwing (std::strtod (value.c_str(), nullptr));
        }
        else if (field == "length")
        {
            track.length = std::clamp (std::atoi (value.c_str()), 0, maxSteps);
        }
        else if (field == "shiftMs")
        {
            track.timingShiftMs = clampShift (std::strtod (value.c_str(), nullptr));
        }
        else if (field == "cut")
        {
            if      (value == "off")    track.cutGroup = CutGroup::off;
            else if (value == "own")    track.cutGroup = CutGroup::own;
            else if (value == "1")      track.cutGroup = CutGroup::group1;
            else if (value == "2")      track.cutGroup = CutGroup::group2;
            else if (value == "3")      track.cutGroup = CutGroup::group3;
            else if (value == "4")      track.cutGroup = CutGroup::group4;
        }
        else if (field == "prob")
        {
            track.probability.clear();
            std::istringstream values (value);
            std::string item;
            while (std::getline (values, item, ',')
                   && (int) track.probability.size() < maxSteps)
                track.probability.push_back (
                    clampProbability (std::strtod (trim (item).c_str(), nullptr)));
        }
    }
    return sawHeader;
}

bool Groove::saveTo (const std::string& path) const
{
    std::ofstream f (path, std::ios::binary | std::ios::trunc);
    if (! f) return false;
    const auto text = serialise();
    f.write (text.data(), (std::streamsize) text.size());
    return f.good();
}

bool Groove::loadFrom (const std::string& path, Groove& out)
{
    std::ifstream f (path, std::ios::binary);
    if (! f) { out = Groove {}; return false; }

    std::ostringstream buffer;
    buffer << f.rdbuf();
    return parse (buffer.str(), out);
}

} // namespace dtk
