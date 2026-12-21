// Alembic.h - distils synth patches that sound like a sample (no JUCE dependency).
//
// 1. The sample is analysed once (onset-aligned, up to 2.5 s, 22.05 kHz mono): a 32-band mel spectrogram, its loudness
//    curve, how tonal or noisy every frame is, where the energy sits in every frame, its envelope and its pitch (YIN).
//    The pitch sets the patch root so note 60 plays the sample's pitch.
// 2. Six "islands" search at once (their renders are shared out over three quarters of the CPU) with CMA-ES: an evolution strategy that
//    also learns which genes have to move together (a covariance matrix), so it finds good patches in fewer tries than
//    random steps. Each island starts from different guesses read off the analysis, so the six results differ; each
//    becomes one branch of the plant, and it grows while its match improves. At the end every island is polished
//    gene by gene.
// 3. Distance (dB-like) = spectrogram difference (the attack counts double) + loudness curve + average spectrum
//    + tonal/noisy difference + brightness-over-time difference.
// Deterministic for a given seed.
#pragma once

#include "Synth.h"
#include "Transmuter.h"   // Audio, detectF0, activeRms, resample
#include <atomic>
#include <cstring>
#include <thread>

namespace poly
{

struct Target
{
    static constexpr double kRate = 22050.0;
    static constexpr int kN = 1024, kHop = 256, kBands = 32;
    static constexpr double kMaxSeconds = 2.5;
    int frames = 0, samples = 0, hold = 0;
    std::vector<float> spec;        // frames x bands, dB
    std::vector<float> loud;        // frames, dB
    std::vector<float> tonal;       // frames, 0 = noise .. 1 = clear partials
    std::vector<float> bright;      // frames, centre of energy in bands
    std::vector<float> weight;      // frames, how much each frame counts
    std::vector<float> mfcc;        // frames x kCeps: the spectral shape as the ear groups it (timbre), loudness removed
    static constexpr int kCeps = 12;
    std::array<float, kBands> avg {};
    float specMax = 0.0f;
    float rms = 0.0f, root = 0.0f, flatness = 0.0f, centroid = 1000.0f, attack = 0.01f, decay = 0.5f, sustain = 0.5f;
    bool pitched = false;
    bool valid() const { return frames > 4; }
};

namespace gp
{
// MFCC 1..12 from the 32 mel bands in dB (a DCT-II); c0 (overall loudness) is left out, it is compared separately
inline void mfccOf (const std::vector<float>& spec, int frames, float floorDb, std::vector<float>& out)
{
    static const auto table = []
    {
        std::array<float, Target::kCeps * Target::kBands> t {};
        for (int k = 0; k < Target::kCeps; ++k)
            for (int b = 0; b < Target::kBands; ++b) t[(size_t) (k * Target::kBands + b)] = (float) (std::cos (3.14159265358979 * (k + 1) * (b + 0.5) / Target::kBands) * 2.0 / Target::kBands);
        return t;
    }();
    out.assign ((size_t) frames * Target::kCeps, 0.0f);
    for (int f = 0; f < frames; ++f)
        for (int k = 0; k < Target::kCeps; ++k)
        {
            float acc = 0.0f;
            for (int b = 0; b < Target::kBands; ++b) acc += std::max (floorDb, spec[(size_t) (f * Target::kBands + b)]) * table[(size_t) (k * Target::kBands + b)];
            out[(size_t) (f * Target::kCeps + k)] = acc;
        }
}

inline float fastLog2 (float x)
{
    uint32_t u; std::memcpy (&u, &x, 4);
    const float e = (float) (int) ((u >> 23) & 255) - 128.0f;
    u = (u & 0x007fffffu) | 0x3f800000u; float m; std::memcpy (&m, &u, 4);
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}

struct Analyser
{
    FFT fft;
    std::vector<float> win, re, im, pw;
    std::vector<int> bandLo, bandHi;
    Analyser()
    {
        fft.init (Target::kN);
        win = detail::hannWindow (Target::kN);
        re.resize ((size_t) Target::kN); im.resize ((size_t) Target::kN); pw.resize ((size_t) Target::kN / 2 + 1);
        auto mel = [] (double hz) { return 2595.0 * std::log10 (1.0 + hz / 700.0); };
        auto hz = [] (double m) { return 700.0 * (std::pow (10.0, m / 2595.0) - 1.0); };
        const double m0 = mel (40.0), m1 = mel (10000.0);
        for (int b = 0; b < Target::kBands; ++b)
        {
            const double lo = hz (m0 + (m1 - m0) * b / Target::kBands), hi = hz (m0 + (m1 - m0) * (b + 1) / Target::kBands);
            const int kl = std::max (1, (int) std::floor (lo * Target::kN / Target::kRate));
            const int kh = std::max (kl + 1, (int) std::ceil (hi * Target::kN / Target::kRate));
            bandLo.push_back (kl); bandHi.push_back (std::min (kh, Target::kN / 2));
        }
    }
    // mono signal -> per frame: band powers (dB), loudness (dB), tonality (0..1), brightness (band index)
    void analyse (const float* x, int n, int frames, std::vector<float>& spec, std::vector<float>& loud,
                  std::vector<float>& tonal, std::vector<float>& bright, float* flat = nullptr, float* cent = nullptr)
    {
        spec.assign ((size_t) frames * Target::kBands, -120.0f);
        loud.assign ((size_t) frames, -120.0f);
        tonal.assign ((size_t) frames, 0.0f);
        bright.assign ((size_t) frames, 0.0f);
        double flatAcc = 0.0, centAcc = 0.0, wAcc = 0.0;
        const int kLo = 3, kHi = std::min (Target::kN / 2, (int) (9000.0 * Target::kN / Target::kRate));
        double eNext = 0.0;
        for (int f = 0; f < frames; ++f)
        {
            double e = 0.0;
            if ((f & 1) == 0)
            {   // two frames per transform (one as the real part, one as the imaginary part): half the work
                auto fill = [&] (int fr, std::vector<float>& d)
                {
                    const int s = fr * Target::kHop - Target::kN / 2;
                    double acc = 0.0;
                    for (int i = 0; i < Target::kN; ++i) { const int k = s + i; const float v = (k >= 0 && k < n) ? x[k] : 0.0f; d[(size_t) i] = v * win[(size_t) i]; acc += (double) v * v; }
                    return acc;
                };
                e = fill (f, re);
                if (f + 1 < frames) eNext = fill (f + 1, im); else std::fill (im.begin(), im.end(), 0.0f);
                fft.forward (re.data(), im.data());
            }
            else e = eNext;
            loud[(size_t) f] = 10.0f * std::log10 ((float) (e / Target::kN) + 1.0e-12f);
            for (int k = 0; k <= Target::kN / 2; ++k)
            {
                const size_t j = (size_t) ((Target::kN - k) & (Target::kN - 1)), q = (size_t) k;
                const float a = (f & 1) == 0 ? re[q] + re[j] : im[q] + im[j], b = (f & 1) == 0 ? im[q] - im[j] : re[j] - re[q];
                pw[q] = 0.25f * (a * a + b * b);
            }
            double bsum = 0.0, bw = 0.0;
            for (int b = 0; b < Target::kBands; ++b)
            {
                double acc = 0.0;
                for (int k = bandLo[(size_t) b]; k < bandHi[(size_t) b]; ++k) acc += pw[(size_t) k];
                const double avgP = acc / (bandHi[(size_t) b] - bandLo[(size_t) b]);
                spec[(size_t) f * Target::kBands + (size_t) b] = 10.0f * std::log10 ((float) avgP + 1.0e-12f);
                bsum += avgP * b; bw += avgP;
            }
            bright[(size_t) f] = bw > 1.0e-12 ? (float) (bsum / bw) : 0.0f;
            // spectral flatness (geometric / arithmetic mean) of 80 Hz .. 9 kHz: noise ~ 1, clear partials ~ 0
            double lsum = 0.0, psum = 0.0;
            for (int k = kLo; k < kHi; ++k) { lsum += fastLog2 (pw[(size_t) k] + 1.0e-12f); psum += pw[(size_t) k]; }
            const int cnt = kHi - kLo;
            const double fl = psum > 1.0e-9 ? std::exp2 (lsum / cnt) / (psum / cnt) : 1.0;
            tonal[(size_t) f] = (float) std::clamp (1.0 - std::pow (fl, 0.35), 0.0, 1.0);
            if (flat && psum > 1.0e-9)
            {
                double c = 0.0; for (int k = kLo; k < kHi; ++k) c += pw[(size_t) k] * k;
                flatAcc += e * fl; centAcc += e * (c / psum) * Target::kRate / Target::kN; wAcc += e;
            }
        }
        if (flat) *flat = wAcc > 0.0 ? (float) (flatAcc / wAcc) : 0.0f;
        if (cent) *cent = wAcc > 0.0 ? (float) (centAcc / wAcc) : 1000.0f;
    }
};

// index of the first sample within 40 dB of the peak (minus a few samples), the same rule for the sample and the candidates
inline size_t onsetOf (const float* x, size_t n)
{
    float pk = 0.0f; for (size_t i = 0; i < n; ++i) pk = std::max (pk, std::fabs (x[i]));
    size_t on = 0; while (on < n && std::fabs (x[on]) < pk * 0.01f) ++on;
    return on > 64 ? on - 64 : 0;
}

inline std::vector<float> toMono22k (const Audio& a)
{
    std::vector<float> m ((size_t) a.size());
    for (int i = 0; i < a.size(); ++i) m[(size_t) i] = 0.5f * (a.ch[0][(size_t) i] + a.ch[1][(size_t) i]);
    return std::fabs (a.sr - Target::kRate) < 1.0 ? m : resampleClean (m, a.sr, Target::kRate);   // (without a low-pass, hats and noise above 11 kHz folded into the analysis)
}
} // namespace gp

inline Target makeTarget (const Audio& src)
{
    Target t;
    if (src.size() < 256) return t;
    std::vector<float> m = gp::toMono22k (src);
    {   // remove DC and subsonic rumble (2nd order, 10 Hz: at 20 Hz every 808 looked thinner than it is); the synth has its own DC blocker
        const float rc = std::exp (-6.2831853f * 10.0f / (float) Target::kRate);
        for (int pass = 0; pass < 2; ++pass) { float x1 = 0.0f, y1 = 0.0f; for (auto& v : m) { const float y = v - x1 + rc * y1; x1 = v; y1 = y; v = y; } }
    }
    float pk = 0.0f; for (float v : m) pk = std::max (pk, std::fabs (v));
    if (pk < 1.0e-5f) return t;
    const size_t on = gp::onsetOf (m.data(), m.size());
    m.erase (m.begin(), m.begin() + (long) on);
    const int maxN = (int) (Target::kMaxSeconds * Target::kRate);
    const int n = std::min ((int) m.size(), maxN);
    t.samples = n;
    t.frames = n / Target::kHop + 1;
    gp::Analyser an;
    an.analyse (m.data(), n, t.frames, t.spec, t.loud, t.tonal, t.bright, &t.flatness, &t.centroid);
    const float lmax = *std::max_element (t.loud.begin(), t.loud.end());
    t.specMax = *std::max_element (t.spec.begin(), t.spec.end());
    // the key is released where the final fade starts (a fast fall after the last loud frame); a slow decay keeps it down
    {
        int last = 0; for (int f = 0; f < t.frames; ++f) if (t.loud[(size_t) f] > lmax - 12.0f) last = f;
        const int span = (int) (0.3 * Target::kRate / Target::kHop);
        const int g = std::min (t.frames - 1, last + span);
        const bool released = last < t.frames - span && t.loud[(size_t) last] - t.loud[(size_t) g] > 25.0f && last > t.frames / 4;
        t.hold = released ? std::max (256, last * Target::kHop) : n;
    }
    // frame weights: loud frames count more, and the attack (first 100 ms) counts double
    t.weight.resize ((size_t) t.frames);
    const int atkFrames = (int) (0.1 * Target::kRate / Target::kHop);
    for (int f = 0; f < t.frames; ++f)
    {
        const float rel = std::max (-60.0f, t.loud[(size_t) f] - lmax);
        t.weight[(size_t) f] = (0.15f + std::pow (10.0f, rel / 20.0f)) * (f <= atkFrames ? 2.0f : 1.0f);
    }
    for (int b = 0; b < Target::kBands; ++b)
    {
        double acc = 0.0, w = 0.0;
        for (int f = 0; f < t.frames; ++f) { acc += std::pow (10.0, t.spec[(size_t) f * Target::kBands + b] / 10.0) * t.weight[(size_t) f]; w += t.weight[(size_t) f]; }
        t.avg[(size_t) b] = 10.0f * std::log10 ((float) (acc / w) + 1.0e-12f);
    }
    gp::mfccOf (t.spec, t.frames, t.specMax - 60.0f, t.mfcc);
    int peakF = 0; for (int f = 0; f < t.frames; ++f) if (t.loud[(size_t) f] > t.loud[(size_t) peakF]) peakF = f;
    t.attack = std::max (0.001f, (float) (peakF * Target::kHop / Target::kRate));
    int dF = peakF; while (dF < t.frames - 1 && t.loud[(size_t) dF] > lmax - 20.0f) ++dF;
    t.decay = std::max (0.02f, (float) ((dF - peakF) * Target::kHop / Target::kRate));
    t.sustain = std::clamp (std::pow (10.0f, (t.loud[(size_t) std::min (t.frames - 1, peakF + (t.frames - peakF) * 7 / 10)] - lmax) / 20.0f), 0.0f, 1.0f);
    Audio a2; a2.sr = Target::kRate; a2.resize (n);
    std::copy (m.begin(), m.begin() + n, a2.ch[0].begin()); std::copy (m.begin(), m.begin() + n, a2.ch[1].begin());
    const float f0 = detail::detectF0 (a2);
    t.pitched = f0 > 0.0f && t.flatness < 0.35f;
    t.root = t.pitched ? 12.0f * std::log2 (f0 / 261.6256f) : 0.0f;
    t.rms = activeRms (a2);
    return t;
}

// gives the patch the sample's loudness (sets patch.level) and returns the candidate's distance to the target
class Evaluator
{
public:
    explicit Evaluator (const Target& t) : tg (t) {}

    // the pieces of the distance (all roughly in dB): spectrogram, loudness curve, average spectrum, tonal/noisy, brightness, timbre (MFCC)
    struct Parts { float spec = 999, loud = 0, avg = 0, tonal = 0, bright = 0, mfcc = 0; bool ok = false; };
    static float v8Score (const Parts& q) { return q.spec + 0.7f * q.loud + 0.5f * q.avg + 12.0f * q.tonal + 0.8f * q.bright; }
    static float score (const Parts& q, float mfccWeight) { return v8Score (q) + mfccWeight * q.mfcc; }
    float mfccWeight = 0.6f;

    float distance (Patch& p) { const Parts q = parts (p); return q.ok ? score (q, mfccWeight) : 999.0f; }

    Parts parts (Patch& p)
    {
        const NoDenormals nd;
        Parts out;
        p.level = 1.0f;
        // render a little longer, then cut off the start the same way as the sample's (slow attacks line up)
        const int extra = tg.samples / 4;
        renderPatch (p, Target::kRate, 60, tg.hold, tg.samples + extra, L, R, 11);
        full.resize (L.size());
        for (size_t i = 0; i < L.size(); ++i) full[i] = 0.5f * (L[i] + R[i]);
        const size_t on = std::min ((size_t) extra, gp::onsetOf (full.data(), full.size()));
        mono.assign (full.begin() + (long) on, full.begin() + (long) on + tg.samples);
        float pk = 0.0f; for (float v : mono) pk = std::max (pk, std::fabs (v));
        if (pk < 1.0e-6f || ! std::isfinite (pk)) return out;
        a.sr = Target::kRate; a.ch[0] = mono; a.ch[1] = mono;
        const float r = activeRms (a);
        const float gain = r > 1.0e-7f ? tg.rms / r : 1.0f;
        p.level = std::clamp (gain, 0.01f, 40.0f);
        for (auto& v : mono) v *= gain;
        an.analyse (mono.data(), tg.samples, tg.frames, spec, loud, tonal, bright);

        const float lmaxT = *std::max_element (tg.loud.begin(), tg.loud.end());
        const float floorDb = tg.specMax - 60.0f;   // quieter than 60 dB under the loudest band: inaudible, not compared
        double sd = 0.0, ld = 0.0, td = 0.0, bd = 0.0, ws = 0.0;
        std::array<double, Target::kBands> av {};
        for (int f = 0; f < tg.frames; ++f)
        {
            const float w = tg.weight[(size_t) f];
            double fsum = 0.0;
            for (int b = 0; b < Target::kBands; ++b)
            {
                const size_t k = (size_t) f * Target::kBands + (size_t) b;
                fsum += std::fabs (std::max (floorDb, tg.spec[k]) - std::max (floorDb, spec[k]));
                av[(size_t) b] += std::pow (10.0, spec[k] / 10.0) * w;
            }
            sd += w * fsum / Target::kBands;
            ld += w * std::fabs (std::max (lmaxT - 60.0f, tg.loud[(size_t) f]) - std::max (lmaxT - 60.0f, loud[(size_t) f]));
            td += w * std::fabs (tg.tonal[(size_t) f] - tonal[(size_t) f]);
            bd += w * std::fabs (tg.bright[(size_t) f] - bright[(size_t) f]);
            ws += w;
        }
        double ad = 0.0;
        for (int b = 0; b < Target::kBands; ++b)
            ad += std::fabs (std::max (floorDb, tg.avg[(size_t) b]) - std::max (floorDb, 10.0f * std::log10 ((float) (av[(size_t) b] / ws) + 1.0e-12f)));
        // timbre: MFCC difference per frame, the low coefficients (overall shape) count more than the fine ones
        gp::mfccOf (spec, tg.frames, floorDb, mf);
        double md = 0.0;
        for (int f = 0; f < tg.frames; ++f)
        {
            double fs = 0.0;
            for (int k = 0; k < Target::kCeps; ++k) fs += std::fabs (tg.mfcc[(size_t) (f * Target::kCeps + k)] - mf[(size_t) (f * Target::kCeps + k)]) * (k < 4 ? 1.5 : 1.0);
            md += tg.weight[(size_t) f] * fs / Target::kCeps;
        }
        out.spec = (float) (sd / ws); out.loud = (float) (ld / ws); out.avg = (float) (ad / Target::kBands);
        out.tonal = (float) (td / ws); out.bright = (float) (bd / ws); out.mfcc = (float) (md / ws); out.ok = true;
        return out;
    }

    // distance -> 0..100 % "match"
    static float matchPercent (float d) { return std::clamp (100.0f * std::exp (-d / 14.0f), 0.0f, 100.0f); }

private:
    const Target& tg;
    gp::Analyser an;
    std::vector<float> L, R, full, mono, spec, loud, tonal, bright, mf;
    Audio a;
};

// sets patch.level so the patch is as loud as `refRms` (activeRms of the sample) - used for mutations and gene edits
inline void calibrateLevel (Patch& p, float refRms, float seconds = 0.6f)
{
    const NoDenormals nd;
    Patch q = p; q.level = 1.0f;
    std::vector<float> L, R;
    const int n = (int) (seconds * Target::kRate);
    renderPatch (q, Target::kRate, 60, n * 3 / 4, n, L, R, 5);
    Audio a; a.sr = Target::kRate; a.ch[0] = L; a.ch[1] = R;
    const float r = activeRms (a);
    p.level = r > 1.0e-7f && refRms > 0.0f ? std::clamp (refRms / r, 0.01f, 40.0f) : 1.0f;
}

// ---- CMA-ES (Hansen's (mu/mu_w, lambda) with rank-one and rank-mu updates), box [0,1] by reflection ----
class Cma
{
public:
    void init (const std::vector<double>& start, double sigma0, uint64_t seed)
    {
        n = (int) start.size(); m = start; sigma = sigma0; rng = Rng (seed); gen = 0;
        lambda = 4 + (int) std::floor (3.0 * std::log ((double) n)); mu = lambda / 2;
        w.resize ((size_t) mu); double sw = 0.0;
        for (int i = 0; i < mu; ++i) { w[(size_t) i] = std::log (mu + 0.5) - std::log (i + 1.0); sw += w[(size_t) i]; }
        double sw2 = 0.0; for (auto& x : w) { x /= sw; sw2 += x * x; }
        mueff = 1.0 / sw2;
        cc = (4.0 + mueff / n) / (n + 4.0 + 2.0 * mueff / n);
        cs = (mueff + 2.0) / (n + mueff + 5.0);
        c1 = 2.0 / ((n + 1.3) * (n + 1.3) + mueff);
        cmu = std::min (1.0 - c1, 2.0 * (mueff - 2.0 + 1.0 / mueff) / ((n + 2.0) * (n + 2.0) + mueff));
        damps = 1.0 + 2.0 * std::max (0.0, std::sqrt ((mueff - 1.0) / (n + 1.0)) - 1.0) + cs;
        chiN = std::sqrt ((double) n) * (1.0 - 1.0 / (4.0 * n) + 1.0 / (21.0 * n * n));
        pc.assign ((size_t) n, 0.0); ps.assign ((size_t) n, 0.0);
        C.assign ((size_t) (n * n), 0.0); B.assign ((size_t) (n * n), 0.0); D.assign ((size_t) n, 1.0);
        for (int i = 0; i < n; ++i) { C[(size_t) (i * n + i)] = 1.0; B[(size_t) (i * n + i)] = 1.0; }
        evals = 0; eigenAt = 0;
    }

    int lambdaSize() const { return lambda; }

    // a new population (already inside [0,1])
    void ask (std::vector<std::vector<double>>& pop)
    {
        pop.resize ((size_t) lambda);
        std::vector<double> z ((size_t) n), y ((size_t) n);
        for (auto& x : pop)
        {
            x.resize ((size_t) n);
            for (int i = 0; i < n; ++i) z[(size_t) i] = gauss() * D[(size_t) i];
            for (int i = 0; i < n; ++i) { double s = 0.0; for (int j = 0; j < n; ++j) s += B[(size_t) (i * n + j)] * z[(size_t) j]; y[(size_t) i] = s; }
            for (int i = 0; i < n; ++i) x[(size_t) i] = reflect (m[(size_t) i] + sigma * y[(size_t) i]);
        }
    }

    void tell (const std::vector<std::vector<double>>& pop, const std::vector<float>& fit)
    {
        std::vector<int> idx ((size_t) lambda);
        for (int i = 0; i < lambda; ++i) idx[(size_t) i] = i;
        std::sort (idx.begin(), idx.end(), [&] (int a, int b) { return fit[(size_t) a] < fit[(size_t) b]; });
        const std::vector<double> old = m;
        for (int i = 0; i < n; ++i) { double s = 0.0; for (int k = 0; k < mu; ++k) s += w[(size_t) k] * pop[(size_t) idx[(size_t) k]][(size_t) i]; m[(size_t) i] = s; }
        std::vector<double> yw ((size_t) n), t ((size_t) n);
        for (int i = 0; i < n; ++i) yw[(size_t) i] = (m[(size_t) i] - old[(size_t) i]) / sigma;
        // C^-1/2 * yw = B D^-1 B^T yw
        for (int i = 0; i < n; ++i) { double s = 0.0; for (int j = 0; j < n; ++j) s += B[(size_t) (j * n + i)] * yw[(size_t) j]; t[(size_t) i] = s / D[(size_t) i]; }
        const double csn = std::sqrt (cs * (2.0 - cs) * mueff);
        double psn = 0.0;
        for (int i = 0; i < n; ++i)
        {
            double s = 0.0; for (int j = 0; j < n; ++j) s += B[(size_t) (i * n + j)] * t[(size_t) j];
            ps[(size_t) i] = (1.0 - cs) * ps[(size_t) i] + csn * s;
            psn += ps[(size_t) i] * ps[(size_t) i];
        }
        psn = std::sqrt (psn);
        ++gen; evals += lambda;
        const bool hsig = psn / std::sqrt (1.0 - std::pow (1.0 - cs, 2.0 * gen)) / chiN < 1.4 + 2.0 / (n + 1.0);
        const double ccn = std::sqrt (cc * (2.0 - cc) * mueff);
        for (int i = 0; i < n; ++i) pc[(size_t) i] = (1.0 - cc) * pc[(size_t) i] + (hsig ? ccn * yw[(size_t) i] : 0.0);
        const double c1a = c1 * (hsig ? 1.0 : 1.0 - cc * (2.0 - cc));
        for (int i = 0; i < n; ++i)
            for (int j = 0; j <= i; ++j)
            {
                double rmu = 0.0;
                for (int k = 0; k < mu; ++k)
                {
                    const auto& x = pop[(size_t) idx[(size_t) k]];
                    rmu += w[(size_t) k] * ((x[(size_t) i] - old[(size_t) i]) / sigma) * ((x[(size_t) j] - old[(size_t) j]) / sigma);
                }
                const double v = (1.0 - c1a - cmu) * C[(size_t) (i * n + j)] + c1 * pc[(size_t) i] * pc[(size_t) j] + cmu * rmu;
                C[(size_t) (i * n + j)] = v; C[(size_t) (j * n + i)] = v;
            }
        sigma *= std::exp ((cs / damps) * (psn / chiN - 1.0));
        sigma = std::clamp (sigma, 1.0e-4, 0.6);
        if (evals - eigenAt > lambda / (c1 + cmu) / n / 10.0) { eigenAt = evals; eigen(); }
    }

    double sigma = 0.2;
    std::vector<double> m;

private:
    static double reflect (double x)
    {
        for (int k = 0; k < 4 && (x < 0.0 || x > 1.0); ++k) x = x < 0.0 ? -x : 2.0 - x;
        return std::clamp (x, 0.0, 1.0);
    }
    double gauss() { const double u1 = std::max (1.0e-9, (double) rng.uni()), u2 = rng.uni(); return std::sqrt (-2.0 * std::log (u1)) * std::cos (6.283185307 * u2); }

    // Jacobi eigen decomposition of C -> B (columns = eigenvectors), D = sqrt(eigenvalues)
    void eigen()
    {
        std::vector<double> A = C, V ((size_t) (n * n), 0.0);
        for (int i = 0; i < n; ++i) V[(size_t) (i * n + i)] = 1.0;
        for (int sweep = 0; sweep < 12; ++sweep)
        {
            double off = 0.0;
            for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) off += A[(size_t) (i * n + j)] * A[(size_t) (i * n + j)];
            if (off < 1.0e-18) break;
            for (int p = 0; p < n; ++p)
                for (int q = p + 1; q < n; ++q)
                {
                    const double apq = A[(size_t) (p * n + q)];
                    if (std::fabs (apq) < 1.0e-14) continue;
                    const double app = A[(size_t) (p * n + p)], aqq = A[(size_t) (q * n + q)];
                    const double th = 0.5 * (aqq - app) / apq;
                    const double tt = (th >= 0 ? 1.0 : -1.0) / (std::fabs (th) + std::sqrt (th * th + 1.0));
                    const double c = 1.0 / std::sqrt (tt * tt + 1.0), s = tt * c;
                    for (int k = 0; k < n; ++k)
                    {
                        const double akp = A[(size_t) (k * n + p)], akq = A[(size_t) (k * n + q)];
                        A[(size_t) (k * n + p)] = c * akp - s * akq; A[(size_t) (k * n + q)] = s * akp + c * akq;
                    }
                    for (int k = 0; k < n; ++k)
                    {
                        const double apk = A[(size_t) (p * n + k)], aqk = A[(size_t) (q * n + k)];
                        A[(size_t) (p * n + k)] = c * apk - s * aqk; A[(size_t) (q * n + k)] = s * apk + c * aqk;
                    }
                    for (int k = 0; k < n; ++k)
                    {
                        const double vkp = V[(size_t) (k * n + p)], vkq = V[(size_t) (k * n + q)];
                        V[(size_t) (k * n + p)] = c * vkp - s * vkq; V[(size_t) (k * n + q)] = s * vkp + c * vkq;
                    }
                }
        }
        for (int i = 0; i < n; ++i) D[(size_t) i] = std::sqrt (std::max (1.0e-20, A[(size_t) (i * n + i)]));
        B = V;
    }

    int n = 0, lambda = 10, mu = 5, gen = 0;
    long evals = 0, eigenAt = 0;
    double mueff = 1, cc = 0, cs = 0, c1 = 0, cmu = 0, damps = 1, chiN = 1;
    std::vector<double> w, pc, ps, C, B, D;
    Rng rng { 1 };
};

class Search
{
public:
    static constexpr int kIslands = 6;

    // start: optional patch to distil from (every island starts there, close by)
    // hint: optional first guess of the neural network: islands 0 and 1 start from it, island 2 near it, the rest from scratch
    Search (const Target& t, uint64_t seed, const Patch* start = nullptr, const Patch* hint = nullptr) : tg (t)
    {
        for (int i = 0; i < kIslands; ++i)
        {
            auto& s = isl[(size_t) i];
            s.rng = Rng (seed + (uint64_t) i * 7919u);
            if (start) { s.seeded = true; s.best = *start; rev = start->rev; }      // (an old sound keeps the old engine)
            else if (hint && i < 3) { s.hinted = true; s.best = *hint; s.hintSpread = i == 2 ? 0.12f : 0.0f; }
        }
        const int hc = (int) std::thread::hardware_concurrency();
        for (int k = std::clamp (hc * 3 / 4, 1, 16); --k >= 0;) evs.push_back (std::make_unique<Evaluator> (t));   // one per thread; a quarter of the CPU stays free for the host
    }

    void setDone (int i) { isl[(size_t) i].done = true; }          // this island has given its sound: the others get its share of the CPU

    // one generation of every island. All the renders go through one queue, so no core waits for the slowest island
    // (the result does not depend on the number of threads)
    void round()
    {
        std::vector<std::pair<int, size_t>> jobs;
        for (int i = 0; i < kIslands; ++i)
        {
            auto& s = isl[(size_t) i]; if (s.done) continue;
            propose (i); s.fit.assign (s.cand.size(), 1.0e9f);
            for (size_t k = 0; k < s.cand.size(); ++k) jobs.push_back ({ i, k });
        }
        parallel (jobs.size(), [&] (size_t j, Evaluator& e) { auto& s = isl[(size_t) jobs[j].first]; s.fit[jobs[j].second] = e.distance (s.cand[jobs[j].second]); });
        parallel ((size_t) kIslands, [&] (size_t i, Evaluator&) { if (! isl[i].done) learn ((int) i); });
        ++rounds;
    }

    // the distance of many patches at once (also sets their levels)
    std::vector<float> distances (std::vector<Patch>& p)
    {
        std::vector<float> d (p.size());
        parallel (p.size(), [&] (size_t j, Evaluator& e) { d[j] = e.distance (p[j]); });
        return d;
    }

    // final touch: every gene a step up and down (all tried at once), then the best of those moves together
    void polish (float step) { for (int i = 0; i < kIslands; ++i) polishOne (i, step); }
    void polishOne (int i, float step)
    {
        Island& s = isl[(size_t) i];
        const int nd = kGenes + (searchRoot() ? 1 : 0);
        for (int pass = 0; pass < 3; ++pass)
        {
            std::vector<Patch> tries; std::vector<int> gene;
            for (int g = 0; g < nd; ++g)
                for (float dir : { step, -step })
                {
                    Patch c = s.best;
                    if (g == kGenes) c.root = std::clamp (c.root + dir * 24.0f, -30.0f, 24.0f); else c.g[(size_t) g] = std::clamp (c.g[(size_t) g] + dir, 0.0f, 1.0f);
                    if (g < kGenes ? c.g[(size_t) g] == s.best.g[(size_t) g] : c.root == s.best.root) continue;
                    tries.push_back (c); gene.push_back (g);
                }
            const auto d = distances (tries);
            std::vector<size_t> good; for (size_t k = 0; k < d.size(); ++k) if (d[k] < s.d) good.push_back (k);
            if (good.empty()) return;
            std::sort (good.begin(), good.end(), [&] (size_t a, size_t b) { return d[a] < d[b]; });
            const float before = s.d;
            std::vector<Patch> mix; std::array<bool, kGenes + 1> moved {}; Patch q = s.best;
            for (size_t k : good)
            {
                const auto g = (size_t) gene[k]; if (moved[g] || mix.size() >= 16) continue;
                moved[g] = true;
                if (g == (size_t) kGenes) q.root = tries[k].root; else q.g[g] = tries[k].g[g];
                mix.push_back (q);
            }
            const auto dm = distances (mix);
            for (size_t k = 0; k < mix.size(); ++k) if (dm[k] < s.d) { s.d = dm[k]; s.best = mix[k]; }
            if (before - s.d < 0.02f) return;
        }
    }
    // test switches: the v8 synth (no osc 3 / vowel / noise envelope) and the weight of the timbre (MFCC) term
    bool v9Genes = true;
    void setMfccWeight (float w) { for (auto& e : evs) e->mfccWeight = w; }

    int rounds = 0;
    struct Island
    {
        Patch best; float d = 1.0e9f;
        bool started = false, seeded = false, hinted = false, done = false;
        float hintSpread = 0.0f;
        int stall = 0;
        Cma cma;
        std::vector<std::vector<double>> pop; std::vector<Patch> cand; std::vector<float> fit;      // this round's tries
        Rng rng { 1 };
    };
    const Island& island (int i) const { return isl[(size_t) i]; }
    int threadCount() const { return (int) evs.size(); }

private:
    // runs fn (0 .. n - 1, the thread's own evaluator); the calling thread helps
    template <typename Fn> void parallel (size_t n, Fn fn)
    {
        std::atomic<size_t> next { 0 };
        auto work = [&] (size_t t) { for (size_t j; (j = next.fetch_add (1)) < n;) fn (j, *evs[t]); };
        std::vector<std::thread> pool;
        for (size_t t = 1; t < std::min (evs.size(), n); ++t) pool.emplace_back ([&, t] { lowerThreadPriority(); work (t); });
        work (0);
        for (auto& th : pool) th.join();
    }
    bool searchRoot() const { return ! tg.pitched; }
    int dims() const { return kGenes + (searchRoot() ? 1 : 0); }
    std::vector<double> encode (const Patch& p) const
    {
        std::vector<double> x ((size_t) dims());
        for (int i = 0; i < kGenes; ++i) x[(size_t) i] = p.g[(size_t) i];
        if (searchRoot()) x[(size_t) kGenes] = std::clamp ((p.root + 30.0) / 54.0, 0.0, 1.0);
        return x;
    }
    Patch decode (const std::vector<double>& x) const
    {
        Patch p; p.rev = rev;
        for (int i = 0; i < kGenes; ++i) p.g[(size_t) i] = (float) x[(size_t) i];
        if (! tg.pitched) p.g[gFine] = 0.5f;
        if (! v9Genes) { const Patch d; for (int g = kGenesV7; g < kGenes; ++g) p.g[(size_t) g] = d.g[(size_t) g]; }
        p.root = searchRoot() ? (float) (-30.0 + 54.0 * x[(size_t) kGenes]) : tg.root;
        return p;
    }

    Patch guess (Rng& rng)
    {
        Patch p;
        for (auto& v : p.g) v = rng.uni();
        auto inv = [] (float sec, float lo, float hi) { return std::clamp (std::log (sec / lo) / std::log (hi / lo), 0.0f, 1.0f); };
        auto jit = [&] (float x, float s) { return std::clamp (x + (rng.uni() - 0.5f) * 2.0f * s, 0.0f, 1.0f); };
        p.g[gAttack] = jit (inv (tg.attack * 0.8f, 0.0008f, 2.5f), 0.1f);
        p.g[gDecay] = jit (inv (tg.decay * 1.5f, 0.01f, 5.0f), 0.12f);
        p.g[gSustain] = jit (std::sqrt (tg.sustain), 0.15f);
        p.g[gRelease] = jit (0.35f, 0.2f);
        p.g[gNoise] = jit (std::sqrt (std::clamp (tg.flatness * 2.0f, 0.0f, 1.0f)), 0.2f);
        p.g[gCutoff] = jit (std::clamp (std::log (tg.centroid * 2.5f / 40.0f) / std::log (18000.0f / 40.0f), 0.0f, 1.0f), 0.15f);
        p.g[gNoiseTone] = jit (p.g[gCutoff], 0.2f);
        p.g[gReso] = rng.uni() * 0.6f;
        p.g[gFmIndex] = rng.uni() * rng.uni();
        p.g[gLfoDepth] = rng.uni() * 0.25f;
        p.g[gDrive] = rng.uni() * 0.4f;
        p.g[gPitchEnv] = jit (0.5f, tg.pitched ? 0.08f : 0.3f);
        p.g[gFine] = 0.5f;
        p.g[gFiltMode] = rng.uni() * 0.7f;
        // half the guesses get the plucked string, tuned to the analysed decay
        p.g[gString] = rng.chance (0.5f) ? rng.range (0.4f, 1.0f) : 0.0f;
        p.g[gStringDecay] = jit (inv (tg.decay * 3.0f, 0.05f, 8.0f), 0.15f);
        p.g[gHpCut] = rng.uni() * rng.uni() * 0.5f;
        if (! v9Genes) { const Patch d; for (int g = kGenesV7; g < kGenes; ++g) p.g[(size_t) g] = d.g[(size_t) g]; }
        else
        {
            p.g[gOsc3Level] = rng.chance (0.4f) ? rng.uni() : 0.0f;
            p.g[gFormant] = rng.chance (0.3f) ? rng.uni() : 0.0f;
            p.g[gNoiseDecay] = rng.chance (0.5f) ? 1.0f : rng.uni();
        }
        p.root = tg.pitched ? tg.root : rng.range (-24.0f, 12.0f);
        return p;
    }

    // what this island wants to hear next
    void propose (int i)
    {
        Island& s = isl[(size_t) i];
        s.cand.clear();
        if (s.started) { s.cma.ask (s.pop); for (auto& x : s.pop) s.cand.push_back (decode (x)); }
        else if (s.seeded) s.cand.push_back (s.best);
        else if (s.hinted)
        {
            Patch h = s.best;
            if (! v9Genes) { const Patch d; for (int g = kGenesV7; g < kGenes; ++g) h.g[(size_t) g] = d.g[(size_t) g]; }
            if (! tg.pitched) h.root = s.rng.range (-24.0f, 12.0f);
            for (int k = 0; k < (s.hintSpread > 0.0f ? 6 : 1); ++k)
            {
                Patch c = h;
                if (s.hintSpread > 0.0f) for (auto& v : c.g) v = std::clamp (v + (s.rng.uni() - 0.5f) * 2.0f * s.hintSpread, 0.0f, 1.0f);
                s.cand.push_back (c);
            }
        }
        else for (int k = 0; k < 12; ++k) s.cand.push_back (guess (s.rng));
    }

    // what it makes of the distances
    void learn (int i)
    {
        Island& s = isl[(size_t) i];
        bool improved = false;
        for (size_t k = 0; k < s.cand.size(); ++k) if (s.fit[k] < s.d) { s.d = s.fit[k]; s.best = s.cand[k]; improved = true; }
        if (! s.started)
        {
            s.cma.init (encode (s.best), s.seeded ? 0.08 : s.hinted ? (i == 0 ? 0.12 : 0.18) : 0.22, s.rng.next());
            s.started = true;
            return;
        }
        s.cma.tell (s.pop, s.fit);
        s.stall = improved ? 0 : s.stall + 1;
        // stuck: restart around the best with a fresh step size
        if (s.cma.sigma < 0.01 || s.stall > 12) { s.cma.init (encode (s.best), 0.15, s.rng.next()); s.stall = 0; }
    }
    const Target& tg;
    std::array<Island, kIslands> isl;
    std::vector<std::unique_ptr<Evaluator>> evs;      // one per thread
    int rev = kVoiceRev;                              // the engine the found patches play on
};

struct Element { const char* name; struct W { int gene; float w; }; W w[4]; int n; };
inline const Element& element (int i)
{
    static const Element e[6] = {
        { "FIRE",    { { gDrive, 1.0f }, { gFmIndex, 0.8f }, { gCutoff, 0.45f }, { gOsc1Shape, 0.3f } }, 4 },
        { "WATER",   { { gReso, 1.0f }, { gFiltDecay, 0.6f }, { gFiltMode, 0.4f }, { gCutoff, -0.3f } }, 4 },
        { "AIR",     { { gNoise, 1.0f }, { gNoiseTone, 0.6f }, { gWidth, 0.6f }, { gAttack, 0.25f } }, 4 },
        { "EARTH",   { { gSub, 1.0f }, { gOsc2Ratio, -0.5f }, { gCutoff, -0.25f }, { gPitchEnv, -0.15f } }, 4 },
        { "SALT",    { { gDecay, -1.0f }, { gSustain, -1.0f }, { gAttack, -0.5f }, { gRelease, -0.4f } }, 4 },
        { "MERCURY", { { gLfoDepth, 1.0f }, { gLfoRate, 0.5f }, { gOsc2Detune, 0.4f }, { gWidth, 0.4f } }, 4 },
    };
    return e[std::clamp (i, 0, 5)];
}
constexpr int kNumElements = 6;

// reading: 0..1 (weighted mean of its genes, inverted where the weight is negative)
inline float elementValue (const Patch& p, int i)
{
    const auto& e = element (i);
    float s = 0.0f, ws = 0.0f;
    for (int k = 0; k < e.n; ++k) { const float w = e.w[k].w, v = p.g[(size_t) e.w[k].gene]; s += std::fabs (w) * (w >= 0.0f ? v : 1.0f - v); ws += std::fabs (w); }
    return ws > 0.0f ? s / ws : 0.5f;
}
inline void setElement (Patch& p, int i, float target)
{
    const auto& e = element (i);
    for (int it = 0; it < 4; ++it)   // a few passes, because clamping eats part of the move
    {
        const float d = std::clamp (target, 0.0f, 1.0f) - elementValue (p, i);
        if (std::fabs (d) < 1.0e-3f) break;
        for (int k = 0; k < e.n; ++k)
        {
            auto& v = p.g[(size_t) e.w[k].gene];
            v = std::clamp (v + d * (e.w[k].w >= 0.0f ? 1.0f : -1.0f) * std::min (1.0f, std::fabs (e.w[k].w) * 1.4f), 0.0f, 1.0f);
        }
    }
}

// Synplant-style mutation: the branch angle picks a direction in gene space (smoothly: nearby angles = similar sounds),
// the branch length (0..1) how far to go.
inline Patch mutate (const Patch& parent, uint32_t nodeSeed, float angle, float length)
{
    Patch c = parent;
    Rng r (nodeSeed);
    const float amt = 0.04f + 0.55f * length * length;
    for (int gI = 0; gI < kGenes; ++gI)
    {
        if (gI == gFine) continue;
        const float a1 = r.range (-1, 1), b1 = r.range (-1, 1), a2 = r.range (-1, 1), b2 = r.range (-1, 1), ph = r.range (0, 6.2831853f);
        const float dir = a1 * std::cos (angle) + b1 * std::sin (angle) + 0.6f * (a2 * std::cos (2.0f * angle + ph) + b2 * std::sin (2.0f * angle + ph));
        c.g[(size_t) gI] = std::clamp (c.g[(size_t) gI] + dir * amt * 0.7f, 0.0f, 1.0f);
    }
    return c;
}

} // namespace poly
