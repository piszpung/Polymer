// Compares a network on real WAVs: match % of the raw first guess, and after a short search started from that guess.
// usage: nn_eval <list.txt> <net.pnet> [rounds=8]   -> per-file lines + mean
#include "../Source/AlembicNet.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
using namespace poly;
#define main nn_label_main
#include "nn_label.cpp"
#undef main
int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    const int rounds = argc > 3 ? std::atoi (argv[3]) : 8;
    std::ifstream nf (argv[2], std::ios::binary); std::vector<char> nd ((std::istreambuf_iterator<char> (nf)), std::istreambuf_iterator<char>());
    net::Mlp m; if (! m.load (nd.data(), nd.size())) { std::fprintf (stderr, "bad net\n"); return 3; }
    std::ifstream lf (argv[1]); std::string line; int n = 0; double g = 0, s = 0;
    while (std::getline (lf, line))
    {
        if (line.empty()) continue;
        Audio a; if (! readWav (line, a)) continue;
        const Target t = makeTarget (a); if (! t.valid()) continue;
        Evaluator ev (t); Patch p = m.guess (t); const float mg = Evaluator::matchPercent (ev.distance (p));
        Search sr (t, 777 + (uint64_t) n, nullptr, &p); for (int r = 0; r < rounds; ++r) sr.round();
        float best = 1e9f; for (int k = 0; k < Search::kIslands; ++k) best = std::min (best, sr.island (k).d);
        const float ms = Evaluator::matchPercent (best);
        std::printf ("%2d guess %5.1f%%  search %5.1f%%  %s\n", n, mg, ms, line.substr (line.rfind ('/') + 1).c_str());
        g += mg; s += ms; ++n;
    }
    std::printf ("MEAN n=%d guess %.2f%%  after %d rounds %.2f%%\n", n, g / n, rounds, s / n);
    return 0;
}
