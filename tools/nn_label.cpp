// Labels real samples for the network: full Alembic search (no network hint) on each WAV, best genes = label.
// usage: nn_label <list.txt> <outdir> [rounds=45] [maxfiles=0]
//   list.txt: one WAV path per line. Writes <outdir>/<index>.bin = float32 [kFeatures feats, kGenes genes, dist, match%]; skips existing (resumable).
#include "../Source/AlembicNet.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <chrono>
using namespace poly;

static bool readWav (const std::string& path, Audio& a)
{
    std::ifstream f (path, std::ios::binary); if (! f) return false;
    std::vector<unsigned char> d ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    if (d.size() < 44 || std::memcmp (d.data(), "RIFF", 4) || std::memcmp (d.data() + 8, "WAVE", 4)) return false;
    auto u16 = [&] (size_t o) { return (int) (d[o] | (d[o + 1] << 8)); };
    auto u32 = [&] (size_t o) { return (uint32_t) (d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | ((uint32_t) d[o + 3] << 24)); };
    int fmt = 0, ch = 1, bits = 16; double sr = 44100; size_t dataOff = 0, dataLen = 0;
    for (size_t p = 12; p + 8 <= d.size();)
    {
        const uint32_t sz = u32 (p + 4);
        if (! std::memcmp (d.data() + p, "fmt ", 4)) { fmt = u16 (p + 8); ch = u16 (p + 10); sr = u32 (p + 12); bits = u16 (p + 22); if (fmt == 0xFFFE && sz >= 26) fmt = u16 (p + 32); }
        else if (! std::memcmp (d.data() + p, "data", 4)) { dataOff = p + 8; dataLen = std::min<size_t> (sz, d.size() - dataOff); break; }
        p += 8 + sz + (sz & 1);
    }
    if (! dataOff || ch < 1 || bits < 8) return false;
    const int bps = bits / 8; const size_t n = dataLen / (size_t) (bps * ch);
    const size_t maxN = (size_t) (kMaxSeconds * sr);
    const size_t m = std::min (n, maxN);
    a.sr = sr; a.resize ((int) m);
    for (size_t i = 0; i < m; ++i)
        for (int c = 0; c < 2; ++c)
        {
            const unsigned char* q = d.data() + dataOff + (i * (size_t) ch + (size_t) std::min (c, ch - 1)) * (size_t) bps;
            float v = 0;
            if (fmt == 3 && bits == 32) { float x; std::memcpy (&x, q, 4); v = x; }
            else if (bits == 16) v = (int16_t) (q[0] | (q[1] << 8)) / 32768.0f;
            else if (bits == 24) v = (int32_t) ((q[0] << 8) | (q[1] << 16) | ((uint32_t) q[2] << 24)) / 2147483648.0f;
            else if (bits == 32) v = (int32_t) (q[0] | (q[1] << 8) | (q[2] << 16) | ((uint32_t) q[3] << 24)) / 2147483648.0f;
            else if (bits == 8) v = (q[0] - 128) / 128.0f;
            a.ch[c][i] = v;
        }
    return true;
}

int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    const int rounds = argc > 3 ? std::atoi (argv[3]) : 45;
    const int maxFiles = argc > 4 ? std::atoi (argv[4]) : 0;
    std::ifstream lf (argv[1]); std::string line; int idx = -1, done = 0;
    while (std::getline (lf, line))
    {
        ++idx; if (line.empty()) continue;
        char out[512]; std::snprintf (out, sizeof out, "%s/%04d.bin", argv[2], idx);
        { std::ifstream ex (out); if (ex.good()) continue; }
        if (maxFiles && done >= maxFiles) break;
        Audio a; if (! readWav (line, a)) { std::fprintf (stderr, "skip (read) %s\n", line.c_str()); continue; }
        const Target t = makeTarget (a); if (! t.valid()) { std::fprintf (stderr, "skip (invalid) %s\n", line.c_str()); continue; }
        const auto t0 = std::chrono::steady_clock::now();
        Search s (t, 4242 + (uint64_t) idx * 31);
        for (int r = 0; r < rounds; ++r) s.round();
        for (float st : { 0.1f, 0.05f, 0.02f }) s.polish (st);
        int bi = 0; for (int k = 1; k < Search::kIslands; ++k) if (s.island (k).d < s.island (bi).d) bi = k;
        const auto& b = s.island (bi);
        std::vector<float> feat; net::features (t, feat);
        std::vector<float> row (feat); row.insert (row.end(), b.best.g.begin(), b.best.g.end());
        row.push_back (b.d); row.push_back (Evaluator::matchPercent (b.d));
        std::FILE* f = std::fopen (out, "wb"); if (! f) return 3;
        std::fwrite (row.data(), 4, row.size(), f); std::fclose (f);
        ++done;
        std::printf ("%04d d=%.2f match=%.0f%% %.1fs %s\n", idx, b.d, Evaluator::matchPercent (b.d), std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(), line.c_str());
        std::fflush (stdout);
    }
    return 0;
}
