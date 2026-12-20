// 808 test: does the Alembic make good 808s, and do mutations of them stay clean?  usage: test_808 alembic_net.pnet
#include "../Source/AlembicNet.h"
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace poly;

static Audio make808 (int kind, double sr = 44100.0)
{
    Audio a; a.sr = sr; const int n = (int) (2.0 * sr); a.resize (n);
    const double f0 = 49.0;                                  // G1
    double ph = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const double f = f0 * (1.0 + 1.2 * std::exp (-t / 0.03));         // the punch: a fast drop onto the note
        ph += f / sr;
        const double env = std::min (1.0, t / 0.002) * std::exp (-t / (kind == 1 ? 1.6 : 0.9));
        double x = std::sin (6.283185307 * ph) * env;
        if (kind == 1) x = std::tanh (1.6 * x) / std::tanh (1.6);          // long, a little warmth
        if (kind == 2) x = std::tanh (5.0 * x) / std::tanh (5.0);          // distorted
        a.ch[0][(size_t) i] = (float) (x * 0.8);
    }
    a.ch[1] = a.ch[0];
    return a;
}

// the strongest frequency between 25 and 200 Hz in the body (Goertzel scan, 0.1 Hz steps around the best 1 Hz step)
static float subPitch (const std::vector<float>& x, double sr)
{
    auto power = [&] (double f) { const double w = 6.283185307 * f / sr, c = 2 * std::cos (w); double s1 = 0, s2 = 0; for (float v : x) { const double s0 = v + c * s1 - s2; s2 = s1; s1 = s0; } return s1 * s1 + s2 * s2 - c * s1 * s2; };
    double bf = 25, bp = 0;
    for (double f = 25; f <= 200; f += 1.0) { const double p = power (f); if (p > bp) { bp = p; bf = f; } }
    for (double f = bf - 1; f <= bf + 1; f += 0.1) { const double p = power (f); if (p > bp) { bp = p; bf = f; } }
    return (float) bf;
}

struct Stats { float f0 = 0, sub = 0, harsh = -120, jump = 0, peak = 0; bool fin = true; };

// render at note 60 (= the sample's pitch) and measure
static Stats measure (const Patch& p, double sr = 44100.0)
{
    std::vector<float> L, R;
    const int n = (int) (1.6 * sr);
    renderPatch (p, sr, 60, n, n, L, R);
    Stats s;
    for (float v : L) { s.fin &= std::isfinite (v); s.peak = std::max (s.peak, std::fabs (v)); }
    if (! s.fin || s.peak < 1e-5f) return s;
    // pitch of the body (0.15 .. 1.0 s)
    s.f0 = subPitch (std::vector<float> (L.begin() + (long) (0.15 * sr), L.begin() + (long) (1.0 * sr)), sr);
    // energy: below 150 Hz (the sub) and above 2 kHz (harshness), with simple filters
    double e = 0, lo = 0, hi = 0; float lp = 0, lp2 = 0, hp = 0, x1 = 0;
    const float alo = 1.0f - std::exp (-6.2831853f * 150.0f / (float) sr), ahi = std::exp (-6.2831853f * 2000.0f / (float) sr);
    for (size_t i = 0; i < L.size(); ++i)
    {
        const float x = L[i];
        lp += (x - lp) * alo; lp2 += (lp - lp2) * alo;
        hp = ahi * (hp + x - x1); x1 = x;
        e += (double) x * x; lo += (double) lp2 * lp2; hi += (double) hp * hp;
        if (i > 0) s.jump = std::max (s.jump, std::fabs (L[i] - L[i - 1]) / s.peak);
    }
    s.sub = (float) (lo / e);
    s.harsh = (float) (10.0 * std::log10 (hi / e + 1e-12));
    return s;
}

static float cents (float f, float ref) { return f > 0 ? 1200.0f * std::log2 (f / ref) : 9999.0f; }

int main (int argc, char** argv)
{
    net::Mlp mlp;
    if (argc > 1) { std::ifstream f (argv[1], std::ios::binary); std::vector<char> d ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>()); mlp.load (d.data(), d.size()); }
    const char* names[] = { "clean 808", "long warm 808", "distorted 808" };
    int fails = 0;
    for (int kind = 0; kind < 3; ++kind)
    {
        const Audio a = make808 (kind);
        const Target t = makeTarget (a);
        // the original, measured the same way (as if it were a patch: render a sine-like reference from the sample itself)
        Stats ref;
        {
            std::vector<float> L (a.ch[0].begin(), a.ch[0].begin() + (long) (1.6 * a.sr));
            ref.f0 = subPitch (std::vector<float> (L.begin() + (long) (0.15 * a.sr), L.begin() + (long) (1.0 * a.sr)), a.sr);
            double e = 0, lo = 0, hi = 0; float lp = 0, lp2 = 0, hp = 0, x1 = 0;
            const float alo = 1.0f - std::exp (-6.2831853f * 150.0f / 44100.0f), ahi = std::exp (-6.2831853f * 2000.0f / 44100.0f);
            for (float x : L) { lp += (x - lp) * alo; lp2 += (lp - lp2) * alo; hp = ahi * (hp + x - x1); x1 = x; e += (double) x * x; lo += (double) lp2 * lp2; hi += (double) hp * hp; }
            ref.sub = (float) (lo / e); ref.harsh = (float) (10 * std::log10 (hi / e + 1e-12));
        }
        std::printf ("\n== %s: pitch %.1f Hz, detected %s (root %+.1f st), sample: sub %.0f %%, above 2 kHz %.0f dB\n", names[kind], ref.f0, t.pitched ? "yes" : "no", t.root, ref.sub * 100, ref.harsh);

        const Patch hint = mlp.ready() ? mlp.guess (t) : Patch();
        Search s (t, 77, nullptr, mlp.ready() ? &hint : nullptr);
        for (int r = 0; r < 25; ++r) s.round();
        s.polish (0.05f); s.polish (0.02f);
        int bi = 0; for (int k = 1; k < Search::kIslands; ++k) if (s.island (k).d < s.island (bi).d) bi = k;
        const Patch best = s.island (bi).best;
        const Stats b = measure (best);
        const float bc = cents (b.f0, 49.0f);
        std::printf ("  Alembic best (match %.0f %%): pitch %.1f Hz (%+.0f cents), sub %.0f %%, above 2 kHz %.0f dB, largest jump %.2f\n",
                     Evaluator::matchPercent (s.island (bi).d), b.f0, bc, b.sub * 100, b.harsh, b.jump);
        const bool okBest = std::fabs (bc) < 50 && b.sub > ref.sub * 0.7f && b.harsh < ref.harsh + 10 && b.fin;
        if (! okBest) { ++fails; std::printf ("  FAIL  the Alembic 808 is not clean enough\n"); }

        // 20 mutations: short and long branches
        Rng r (5); int pitchOk = 0, subOk = 0, harshOk = 0, clean = 0; float worstJump = 0;
        for (int k = 0; k < 20; ++k)
        {
            Patch m = mutate (best, 1234u + (uint32_t) k, r.range (0, 6.283f), k < 10 ? 0.3f : 0.7f);
            calibrateLevel (m, t.rms);
            const Stats q = measure (m);
            const float c = cents (q.f0, 49.0f);
            const bool p1 = std::fabs (c) < 50 || std::fabs (std::fabs (c) - 1200) < 50;   // the note or an octave
            if (! p1) std::printf ("    mutation %d: %.1f Hz (%+.0f cents)\n", k, q.f0, c);
            pitchOk += p1; subOk += q.sub > 0.4f; harshOk += q.harsh < -15.0f; clean += q.fin && q.jump < 0.5f;
            worstJump = std::max (worstJump, q.jump);
        }
        std::printf ("  20 mutations (10 short, 10 long): on the note (or octave) %d/20, mostly sub (>40 %%) %d/20, not harsh (<-15 dB above 2 kHz) %d/20, no clicks %d/20\n",
                     pitchOk, subOk, harshOk, clean);
    }
    std::printf (fails ? "\n%d FAILED\n" : "\nALL 808 CHECKS PASSED\n", fails);
    return fails;
}
