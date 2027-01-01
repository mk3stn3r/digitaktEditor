#include "Recorder.h"

#include <cstdlib>
#include <numeric>
#include <algorithm>
#include <cmath>

namespace dtk::rec
{

const char* sourceName (Source s)
{
    switch (s)
    {
        case Source::audioInput:  return "Audio input";
        case Source::instruments: return "Hosted instruments";
        case Source::master:      return "Master";
        case Source::track:       return "One track";
    }
    return "Master";
}

//== Capture ==================================================================

std::vector<float> convertRate (const std::vector<float>& in, double from, double to,
                                bool circular)
{
    const int64_t f = std::llround (from), t = std::llround (to);
    if (in.empty() || f <= 0 || t <= 0 || f == t) return in;

    // Output frame k sits at k * down / up in the input, so only `up`
    // different sets of filter weights ever occur and all can be prepared.
    const int64_t g = std::gcd (f, t), up = t / g, down = f / g;

    // Going down, the filter has to close at the new, lower limit.
    const double cutoff = 0.95 * std::min (1.0, (double) t / (double) f);
    const int half = (int) std::ceil (32.0 / cutoff);
    const int taps = 2 * half;
    const double pi = 3.14159265358979323846;

    std::vector<float> weights ((size_t) (up * taps));
    for (int64_t phase = 0; phase < up; ++phase)
    {
        double sum = 0.0;
        std::vector<double> row ((size_t) taps);
        for (int i = 0; i < taps; ++i)
        {
            const double x = (double) (i - half + 1) - (double) phase / (double) up;
            const double u = x / (double) half;
            const double window = std::abs (u) >= 1.0 ? 0.0
                : 0.42 + 0.5 * std::cos (pi * u) + 0.08 * std::cos (2.0 * pi * u);
            const double a = pi * cutoff * x;
            row[(size_t) i] = window * (std::abs (a) < 1e-9 ? 1.0 : std::sin (a) / a);
            sum += row[(size_t) i];
        }
        for (int i = 0; i < taps; ++i)
            weights[(size_t) (phase * taps + i)] = (float) (row[(size_t) i] / sum);
    }

    const int64_t n = (int64_t) in.size();
    std::vector<float> out ((size_t) std::max<int64_t> (1, (n * up + down / 2) / down));
    for (size_t k = 0; k < out.size(); ++k)
    {
        const int64_t at = (int64_t) k * down;
        const int64_t first = at / up - half + 1;
        const float* w = &weights[(size_t) ((at % up) * taps)];
        float sum = 0.0f;
        for (int i = 0; i < taps; ++i)
        {
            int64_t j = first + i;
            if (circular)               j = ((j % n) + n) % n;
            else if (j < 0 || j >= n)   continue;
            sum += w[i] * in[(size_t) j];
        }
        out[k] = sum;
    }
    return out;
}

void Capture::prepare (double sampleRate, double maxSeconds)
{
    rate = sampleRate > 0.0 ? sampleRate : 48000.0;

    const double seconds = std::clamp (maxSeconds, 1.0, 600.0);
    const size_t wanted = (size_t) (rate * seconds);

    active.store (false);
    written.store (0);
    filled.store (false);
    peakLevel.store (0.0f);

    buffer.assign (wanted, 0.0f);
}

void Capture::arm() noexcept
{
    written.store (0);
    filled.store (false);
    peakLevel.store (0.0f);
    active.store (true);
}

void Capture::stop() noexcept
{
    active.store (false);
}

void Capture::write (const float* mono, int numSamples) noexcept
{
    if (! active.load() || mono == nullptr || numSamples <= 0) return;

    const int64_t at = written.load();
    const int64_t room = (int64_t) buffer.size() - at;

    if (room <= 0) { filled.store (true); active.store (false); return; }

    const int n = (int) std::min<int64_t> (room, numSamples);

    float peak = peakLevel.load();
    for (int i = 0; i < n; ++i)
    {
        const float v = mono[i];
        buffer[(size_t) (at + i)] = v;
        peak = std::max (peak, std::fabs (v));
    }
    peakLevel.store (peak);

    written.store (at + n);

    // Stopping here, rather than letting it wrap, is deliberate: a recording
    // that silently overwrote its own beginning would be worse than one that
    // ends early and says so.
    if (n < numSamples) { filled.store (true); active.store (false); }
}

void Capture::writeStereo (const float* left, const float* right,
                           int numSamples) noexcept
{
    if (! active.load() || numSamples <= 0) return;

    if (left == nullptr && right == nullptr) return;
    if (right == nullptr) { write (left, numSamples); return; }
    if (left == nullptr)  { write (right, numSamples); return; }

    const int64_t at = written.load();
    const int64_t room = (int64_t) buffer.size() - at;
    if (room <= 0) { filled.store (true); active.store (false); return; }

    const int n = (int) std::min<int64_t> (room, numSamples);

    // Averaged, not summed: summing two correlated channels would add 6 dB
    // and clip a source that was sitting just under the top.
    float peak = peakLevel.load();
    for (int i = 0; i < n; ++i)
    {
        const float v = 0.5f * (left[i] + right[i]);
        buffer[(size_t) (at + i)] = v;
        peak = std::max (peak, std::fabs (v));
    }
    peakLevel.store (peak);

    written.store (at + n);
    if (n < numSamples) { filled.store (true); active.store (false); }
}

std::vector<float> Capture::take()
{
    active.store (false);

    const int64_t n = std::min<int64_t> (written.load(), (int64_t) buffer.size());
    std::vector<float> out (buffer.begin(), buffer.begin() + (std::ptrdiff_t) std::max<int64_t> (0, n));

    written.store (0);
    filled.store (false);
    peakLevel.store (0.0f);
    return out;
}

double Capture::seconds() const noexcept
{
    return rate > 0.0 ? (double) written.load() / rate : 0.0;
}

double Capture::capacitySeconds() const noexcept
{
    return rate > 0.0 ? (double) buffer.size() / rate : 0.0;
}

double Capture::fullness() const noexcept
{
    if (buffer.empty()) return 0.0;
    return std::clamp ((double) written.load() / (double) buffer.size(), 0.0, 1.0);
}

//== measurement and tidying ==================================================

Levels measure (const float* samples, int numSamples) noexcept
{
    Levels l;
    if (samples == nullptr || numSamples <= 0) return l;

    double sum = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        const float v = samples[i];
        l.peak = std::max (l.peak, std::fabs (v));
        sum += (double) v * (double) v;
    }
    l.rms = (float) std::sqrt (sum / (double) numSamples);
    return l;
}

TrimResult findTrim (const std::vector<float>& samples, double sampleRate,
                     float relativeThreshold, double padMs)
{
    TrimResult r;
    r.endFrame = (int64_t) samples.size();
    if (samples.empty()) return r;

    float peak = 0.0f;
    for (float v : samples) peak = std::max (peak, std::fabs (v));
    if (peak <= 0.0f) return r;

    const float threshold = peak * std::clamp (relativeThreshold, 0.0f, 1.0f);

    int64_t first = -1, last = -1;
    for (int64_t i = 0; i < (int64_t) samples.size(); ++i)
        if (std::fabs (samples[(size_t) i]) > threshold) { first = i; break; }

    if (first < 0) return r;    // never crosses: keep the whole thing

    for (int64_t i = (int64_t) samples.size() - 1; i >= 0; --i)
        if (std::fabs (samples[(size_t) i]) > threshold) { last = i; break; }

    const int64_t pad = (int64_t) (sampleRate * std::max (0.0, padMs) / 1000.0);

    r.startFrame = std::max<int64_t> (0, first - pad);
    r.endFrame = std::min<int64_t> ((int64_t) samples.size(), last + 1 + pad);
    r.trimmed = r.startFrame > 0 || r.endFrame < (int64_t) samples.size();
    return r;
}

std::vector<float> applyTrim (const std::vector<float>& samples,
                              const TrimResult& t)
{
    const int64_t n = (int64_t) samples.size();
    const int64_t from = std::clamp<int64_t> (t.startFrame, 0, n);
    const int64_t to = std::clamp<int64_t> (t.endFrame, from, n);
    return std::vector<float> (samples.begin() + (std::ptrdiff_t) from,
                               samples.begin() + (std::ptrdiff_t) to);
}

float normaliseGain (const std::vector<float>& samples, float target)
{
    float peak = 0.0f;
    for (float v : samples) peak = std::max (peak, std::fabs (v));

    if (peak <= 0.0f) return 1.0f;

    const float g = std::clamp (target, 0.01f, 1.0f) / peak;

    // Only ever brought up or down to the target, never left at a gain so
    // close to 1 that it is just arithmetic noise.
    return std::fabs (g - 1.0f) < 1.0e-4f ? 1.0f : g;
}

//== the stem plan ============================================================

std::string sanitiseName (const std::string& in)
{
    std::string out;
    out.reserve (in.size());

    for (char c : in)
    {
        const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                       || (c >= '0' && c <= '9') || c == '-' || c == '_';
        out += safe ? c : (c == ' ' ? '_' : '-');
    }

    // Collapse the runs a replacement can leave behind, so "my   take!!!"
    // does not become "my---take---".
    std::string tidy;
    for (size_t i = 0; i < out.size(); ++i)
    {
        const bool filler = out[i] == '-' || out[i] == '_';
        if (filler && ! tidy.empty() && (tidy.back() == '-' || tidy.back() == '_'))
            continue;
        tidy += out[i];
    }

    while (! tidy.empty() && (tidy.front() == '-' || tidy.front() == '_'))
        tidy.erase (tidy.begin());
    while (! tidy.empty() && (tidy.back() == '-' || tidy.back() == '_'))
        tidy.pop_back();

    if (tidy.empty()) tidy = "session";
    if (tidy.size() > 64) tidy.resize (64);
    return tidy;
}

StemPlan StemPlan::build (const std::string& sessionName, bool wantMaster,
                          const bool (&tracksWanted)[numStems])
{
    StemPlan plan;
    const std::string base = sanitiseName (sessionName);

    if (wantMaster)
        plan.entries.push_back ({ -1, base + "_master.wav", true });

    for (int i = 0; i < numStems; ++i)
    {
        if (! tracksWanted[i]) continue;

        const bool audio = i < numAudioStems;
        const int shown = audio ? i + 1 : i - numAudioStems + 1;

        std::string name = base + "_" + (audio ? "T" : "M")
                         + std::to_string (shown) + ".wav";

        plan.entries.push_back ({ i, name, false });
    }

    return plan;
}

} // namespace dtk::rec
