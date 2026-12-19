// Generates the training set for Alembic's neural first guess: random synth patches, rendered and analysed exactly
// like a dropped sample, saved as  features (what it sounds like)  +  genes (how it was made).
// usage: nn_dataset <count> <out.bin> [seed]     (float32, rows of kFeatures + kGenes)
#include "../Source/Alembic.h"
#include "../Source/AlembicNet.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
using namespace poly;

// a random patch: uniform genes, but the optional parts (noise, osc 3, vowel, string, FM, LFO...) are often off,
// as in real patches
static Patch randomPatch (Rng& r)
{
    Patch p;
    for (auto& v : p.g) v = r.uni();
    auto maybeOff = [&] (int g, float pOff) { if (r.chance (pOff)) p.g[(size_t) g] = 0.0f; };
    maybeOff (gNoise, 0.4f); maybeOff (gOsc3Level, 0.6f); maybeOff (gFormant, 0.65f); maybeOff (gString, 0.6f);
    maybeOff (gFmIndex, 0.4f); maybeOff (gLfoDepth, 0.5f); maybeOff (gDrive, 0.4f); maybeOff (gSub, 0.4f); maybeOff (gHpCut, 0.5f);
    if (r.chance (0.5f)) p.g[gPitchEnv] = 0.5f + (r.uni() - 0.5f) * 0.1f;
    if (r.chance (0.4f)) p.g[gNoiseDecay] = 1.0f;
    p.g[gFine] = 0.5f;
    p.root = r.range (-30.0f, 18.0f);
    return p;
}

int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    const int count = std::atoi (argv[1]);
    const uint64_t seed = argc > 3 ? (uint64_t) std::atoll (argv[3]) : 1;
    std::FILE* f = std::fopen (argv[2], "wb");
    if (! f) return 3;
    const int nt = std::max (1, (int) std::thread::hardware_concurrency());
    const int row = net::kFeatures + kGenes;
    std::vector<std::vector<float>> parts ((size_t) nt);
    std::vector<std::thread> pool;
    for (int t = 0; t < nt; ++t)
        pool.emplace_back ([&, t]
        {
            Rng r (seed * 1000003u + (uint64_t) t * 7919u);
            auto& out = parts[(size_t) t];
            std::vector<float> L, R, feat;
            const int mine = count / nt + (t < count % nt ? 1 : 0);
            for (int made = 0; made < mine;)
            {
                Patch p = randomPatch (r);
                // render it like a sample: a random note length, 44.1 kHz, then the normal analysis
                const double sr = 44100.0; const int total = (int) (1.6 * sr);
                const int hold = (int) (r.range (0.12f, 1.6f) * sr);
                renderPatch (p, sr, 60, hold, total, L, R, (uint32_t) made);
                Audio a; a.sr = sr; a.ch[0] = L; a.ch[1] = R;
                float pk = 0; for (float v : L) pk = std::max (pk, std::fabs (v));
                if (pk < 1.0e-4f || ! std::isfinite (pk)) continue;
                const Target tg = makeTarget (a);
                if (! tg.valid()) continue;
                net::features (tg, feat);
                out.insert (out.end(), feat.begin(), feat.end());
                // the root the network has to learn is relative to what the analysis found (pitched) or absolute
                Patch q = p;
                out.insert (out.end(), q.g.begin(), q.g.end());
                ++made;
                if (t == 0 && made % 2000 == 0) { std::fprintf (stderr, "%d / %d\r", made * nt, count); }
            }
        });
    for (auto& th : pool) th.join();
    long rows = 0;
    for (auto& v : parts) { std::fwrite (v.data(), sizeof (float), v.size(), f); rows += (long) v.size() / row; }
    std::fclose (f);
    std::printf ("wrote %ld rows of %d floats (%d features + %d genes)\n", rows, row, net::kFeatures, kGenes);
    return 0;
}
