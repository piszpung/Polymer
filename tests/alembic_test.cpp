// Alembic test (no JUCE): the search must get much closer to each sample than random patches do, in a few seconds.
// usage: alembic_test [rounds]
#include "../Source/AlembicNet.h"
#include <fstream>
#include <iterator>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace poly;

static Audio make (int kind, double sr = 44100.0)
{
    Audio a; a.sr = sr; const int n = (int) (sr * 1.5); a.resize (n);
    Rng r (kind + 3);
    switch (kind)
    {
        case 0: {   // plucked string (Karplus-Strong), A3
            const int P = (int) (sr / 220.0); std::vector<float> buf ((size_t) P); for (auto& v : buf) v = r.range (-1, 1);
            for (int i = 0; i < n; ++i) { const int k = i % P; const float y = 0.5f * (buf[(size_t) k] + buf[(size_t) ((k + 1) % P)]) * 0.996f; a.ch[0][(size_t) i] = buf[(size_t) k] * 0.6f; buf[(size_t) k] = y; }
            break; }
        case 1: {   // kick: sine with a pitch drop
            double ph = 0; for (int i = 0; i < n; ++i) { const double t = i / sr; const double f = 50.0 + 180.0 * std::exp (-t / 0.03); ph += f / sr; a.ch[0][(size_t) i] = (float) (std::sin (6.2831853 * ph) * std::exp (-t / 0.35) * 0.9); }
            break; }
        case 2: {   // snare: noise burst + 190 Hz body
            float lp = 0; for (int i = 0; i < n; ++i) { const double t = i / sr; const float w = r.range (-1, 1); lp += (w - lp) * 0.5f; a.ch[0][(size_t) i] = (float) ((lp * 0.8 * std::exp (-t / 0.12)) + 0.5 * std::sin (6.2831853 * 190.0 * t) * std::exp (-t / 0.05)); }
            break; }
        case 3: {   // pad: three detuned saws through a soft low-pass, slow attack, C4
            double p[3] = {}; float lp = 0; for (int i = 0; i < n; ++i) { const double t = i / sr; float s = 0; for (int k = 0; k < 3; ++k) { p[k] += 261.63 * (1.0 + (k - 1) * 0.006) / sr; p[k] -= std::floor (p[k]); s += (float) (2 * p[k] - 1); } lp += (s - lp) * 0.08f; a.ch[0][(size_t) i] = lp * 0.3f * (float) std::min (1.0, t / 0.4); }
            break; }
        default: {  // a patch of the synth itself
            Patch p; Rng q (99); for (auto& v : p.g) v = q.uni(); p.g[gNoise] = 0.1f; p.root = -5.0f;
            std::vector<float> L, R; renderPatch (p, sr, 60, n * 3 / 4, n, L, R); a.ch[0] = L; a.ch[1] = R;
            for (auto& v : a.ch[0]) v *= 2.0f; for (auto& v : a.ch[1]) v *= 2.0f;
            return a; }
    }
    a.ch[1] = a.ch[0];
    return a;
}

// the v6 search ((1+8)-ES per island, 1/5 rule) with the new evaluator: the same number of renders as CMA-ES gets
static float oldSearch (const Target& t, long budget)
{
    Evaluator ev (t); Rng rng (1234); float best = 1e9f; long used = 0;
    for (int isl = 0; isl < 6 && used < budget; ++isl)
    {
        Patch b; for (auto& v : b.g) v = rng.uni(); b.g[gString] = 0.0f; b.g[gHpCut] = 0.0f; b.root = t.root; float d = ev.distance (b); float sig = 0.18f;
        const long mine = budget / 6;
        for (long u = 1; u < mine; u += 8)
        {
            Patch bc; float bd = 1e9f;
            for (int k = 0; k < 8; ++k)
            {
                Patch c = b;
                for (int g = 0; g < gString; ++g) { const float u1 = std::max (1e-6f, rng.uni()), u2 = rng.uni(); c.g[(size_t) g] = std::clamp (c.g[(size_t) g] + std::sqrt (-2 * std::log (u1)) * std::cos (6.2831853f * u2) * sig, 0.0f, 1.0f); }
                const float dd = ev.distance (c); if (dd < bd) { bd = dd; bc = c; }
            }
            if (bd < d) { d = bd; b = bc; sig = std::min (0.35f, sig * 1.25f); } else sig = std::max (0.012f, sig * 0.86f);
        }
        best = std::min (best, d); used += mine;
    }
    return best;
}

int realMain (int argc, char** argv)
{
    const int rounds = argc > 1 ? std::atoi (argv[1]) : 40;
    const char* names[] = { "pluck", "kick", "snare", "pad", "synth" };
    int fails = 0;
    for (int kind = 0; kind < 5; ++kind)
    {
        const Audio a = make (kind);
        const Target t = makeTarget (a);
        Evaluator ev (t);
        // baseline: the best of 60 random patches
        Rng r (5); float base = 1e9f;
        for (int k = 0; k < 60; ++k) { Patch p; for (auto& v : p.g) v = r.uni(); p.root = t.root; base = std::min (base, ev.distance (p)); }
        Search s (t, 1234);
        const auto t0 = std::chrono::steady_clock::now();
        float first = 0;
        for (int i = 0; i < rounds + 3; ++i) { if (i >= rounds) { s.polish (i == rounds ? 0.1f : i == rounds + 1 ? 0.05f : 0.02f); continue; } s.round(); if (i == 0) { first = 1e9f; for (int k = 0; k < Search::kIslands; ++k) first = std::min (first, s.island (k).d); } }
        const double sec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        float best = 1e9f, worst = 0; for (int k = 0; k < Search::kIslands; ++k) { best = std::min (best, s.island (k).d); worst = std::max (worst, s.island (k).d); }
        const long budget = (long) rounds * 6 * 14;
        const float old = oldSearch (t, budget);
        const bool ok = best < base * 0.75f;
        std::printf ("      (v6-style search, same renders, v6 synth: best %5.1f dB = %3.0f%%)\n", old, Evaluator::matchPercent (old));
        if (! ok) ++fails;
        std::printf ("%s %-6s root %+5.1f st  random best %5.1f dB (%3.0f%%)  after guesses %5.1f  after %d rounds: best %5.1f dB (%3.0f%%) worst island %5.1f  %.1f s\n",
                     ok ? "PASS" : "FAIL", names[kind], t.root, base, Evaluator::matchPercent (base), first, rounds, best, Evaluator::matchPercent (best), worst, sec);
    }
    return fails;
}

static net::Mlp gNet;
static bool loadNet (const char* path)
{
    std::ifstream f (path, std::ios::binary);
    std::vector<char> d ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    return ! d.empty() && gNet.load (d.data(), d.size());
}

// how good is the network's guess alone, against the old start (best of 12 guesses read off the analysis)?
static int guessTest()
{
    const char* names[] = { "pluck", "kick", "snare", "pad", "synth" };
    double sn = 0, sg = 0;
    for (int kind = 0; kind < 5; ++kind)
    {
        const Audio a = make (kind); const Target t = makeTarget (a);
        Evaluator ev (t);
        Patch g = gNet.guess (t); const float dn = ev.distance (g);
        Search s (t, 1234); s.round();
        float dg = 1e9f; for (int k = 0; k < Search::kIslands; ++k) dg = std::min (dg, s.island (k).d);
        sn += dn; sg += dg;
        std::printf ("%-6s network guess %6.2f   old start (best of 72 guesses) %6.2f\n", names[kind], dn, dg);
    }
    std::printf ("mean   network guess %6.2f   old start %6.2f   (lower = closer)\n", sn / 5, sg / 5);
    return 0;
}

// A = v8 (old synth, old measure), B = new synth, old measure, C = new synth + timbre measure, D = C + network start (v9)
static uint64_t gBaseSeed = 1234;
static int bench (int rounds, int seeds = 1)
{
    const char* names[] = { "pluck", "kick", "snare", "pad", "synth" };
    const int ncfg = gNet.ready() ? 4 : 3;
    std::printf ("%-6s | %-21s | %-21s | %-21s | %-21s\n", "", "A v8", "B +synth", "C +synth +MFCC", "D +network");
    std::printf ("%-6s | %-10s %-10s | %-10s %-10s | %-10s %-10s | %-10s %-10s\n", "sound", "v8 score", "timbre", "v8 score", "timbre", "v8 score", "timbre", "v8 score", "timbre");
    double sum[4][2] = {};
    for (int kind = 0; kind < 5; ++kind)
    {
        const Audio a = make (kind);
        const Target t = makeTarget (a);
        std::printf ("%-6s", names[kind]);
        for (int cfg = 0; cfg < ncfg; ++cfg)
        {
            double v8 = 0, tb = 0;
            for (int sd = 0; sd < seeds; ++sd)
            {
                const Patch hint = cfg == 3 ? gNet.guess (t) : Patch();
                Search s (t, gBaseSeed + 977 * (uint64_t) sd, nullptr, cfg == 3 ? &hint : nullptr);
                s.v9Genes = cfg > 0;
                s.setMfccWeight (cfg >= 2 ? 0.6f : 0.0f);
                for (int i = 0; i < rounds; ++i) s.round();
                s.polish (0.05f);
                int bi = 0; for (int k = 1; k < Search::kIslands; ++k) if (s.island (k).d < s.island (bi).d) bi = k;
                Patch p = s.island (bi).best; Evaluator judge (t);
                const auto q = judge.parts (p);
                v8 += Evaluator::v8Score (q) / seeds; tb += q.mfcc / seeds;
            }
            sum[cfg][0] += v8; sum[cfg][1] += tb;
            std::printf (" | %-10.2f %-10.2f", v8, tb);
            std::fflush (stdout);
        }
        std::printf ("\n");
    }
    std::printf ("%-6s", "mean");
    for (int cfg = 0; cfg < ncfg; ++cfg) std::printf (" | %-10.2f %-10.2f", sum[cfg][0] / 5, sum[cfg][1] / 5);
    std::printf ("\n(lower = closer; 'v8 score' = the old measure, 'timbre' = MFCC difference)\n");
    return 0;
}

int main (int argc, char** argv)
{
    if (argc > 4 && std::string (argv[1]) == "bench") loadNet (argv[4]);
    if (argc > 5) gBaseSeed = (uint64_t) std::atoll (argv[5]);
    if (argc > 2 && std::string (argv[1]) == "bench") return bench (std::atoi (argv[2]), argc > 3 ? std::atoi (argv[3]) : 1);
    if (argc > 2 && std::string (argv[1]) == "guess") { if (! loadNet (argv[2])) { std::printf ("no network\n"); return 1; } return guessTest(); }
    if (argc > 1 && std::string (argv[1]) == "hand")
    {
        const Audio a = make (0); const Target t = makeTarget (a); Evaluator ev (t);
        std::printf ("pluck: hold %d of %d, att %.3f dec %.3f sus %.2f cent %.0f flat %.3f\n", t.hold, t.samples, t.attack, t.decay, t.sustain, t.centroid, t.flatness);
        float best = 1e9f;
        for (float cut : { 0.45f, 0.55f, 0.65f, 0.75f })
            for (float fe : { 0.5f, 0.65f, 0.8f })
                for (float fd : { 0.3f, 0.5f, 0.7f })
                    for (float dec : { 0.6f, 0.75f, 0.9f })
                    {
                        Patch p; p.g[gOsc1Shape] = 0.667f; p.g[gCutoff] = cut; p.g[gFiltEnv] = fe; p.g[gFiltDecay] = fd; p.g[gAttack] = 0.0f; p.g[gDecay] = dec; p.g[gSustain] = 0.0f; p.g[gReso] = 0.1f; p.g[gWidth] = 0.0f;
                        p.root = t.root; const float d = ev.distance (p);
                        if (d < best) { best = d; std::printf ("cut %.2f fe %.2f fd %.2f dec %.2f -> %.1f dB (%.0f%%)\n", cut, fe, fd, dec, d, Evaluator::matchPercent (d)); }
                    }
        return 0;
    }
    return realMain (argc, argv);
}
