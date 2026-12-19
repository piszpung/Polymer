// AlembicNet.h - the neural first guess of the Alembic (no JUCE dependency).
//
// A small network (multilayer perceptron) trained on random patches of Polymer's own synth: it looks at the same
// analysis of a sound that the Alembic compares (spectrogram, loudness, tonal/noisy, brightness, pitch) and proposes
// genes that would make it. The search then starts some islands from that guess instead of from scratch.
#pragma once

#include "Alembic.h"
#include <cstring>

namespace poly { namespace net {

constexpr int kSteps = 24;                                       // time points (denser at the start, over 1.5 s)
constexpr int kFeatures = kSteps * Target::kBands + kSteps * 3 + 2;

// the analysis of a sound as a fixed-size vector (all roughly 0..1)
inline void features (const Target& t, std::vector<float>& out)
{
    out.assign ((size_t) kFeatures, 0.0f);
    const float lmax = *std::max_element (t.loud.begin(), t.loud.end());
    size_t o = 0;
    for (int i = 0; i < kSteps; ++i)
    {
        const double sec = 1.5 * std::pow ((double) i / (kSteps - 1), 1.7);
        const int f = (int) std::lround (sec * Target::kRate / Target::kHop);
        const bool in = f < t.frames;
        for (int b = 0; b < Target::kBands; ++b)
            out[o++] = in ? (std::clamp (t.spec[(size_t) (f * Target::kBands + b)] - t.specMax, -60.0f, 0.0f) + 60.0f) / 60.0f : 0.0f;
        out[(size_t) (kSteps * Target::kBands + i)] = in ? (std::clamp (t.loud[(size_t) f] - lmax, -60.0f, 0.0f) + 60.0f) / 60.0f : 0.0f;
        out[(size_t) (kSteps * Target::kBands + kSteps + i)] = in ? t.tonal[(size_t) f] : 0.0f;
        out[(size_t) (kSteps * Target::kBands + 2 * kSteps + i)] = in ? t.bright[(size_t) f] / (float) Target::kBands : 0.0f;
    }
    out[(size_t) (kFeatures - 2)] = t.pitched ? t.root / 24.0f : 0.0f;
    out[(size_t) (kFeatures - 1)] = t.pitched ? 1.0f : 0.0f;
}

// weights file: "PNET", int32 layers, then per layer int32 in, int32 out, float W[out][in], float b[out];
// hidden layers use ReLU, the last one a sigmoid (genes are 0..1); the input is standardised with mean / std first
class Mlp
{
public:
    bool load (const void* data, size_t size)
    {
        const char* p = (const char*) data; const char* end = p + size;
        auto rd = [&] (void* dst, size_t n) { if (p + n > end) return false; std::memcpy (dst, p, n); p += n; return true; };
        char magic[4]; int32_t nl = 0;
        if (! rd (magic, 4) || std::memcmp (magic, "PNET", 4) != 0 || ! rd (&nl, 4) || nl < 1 || nl > 8) return false;
        int32_t nin = 0; if (! rd (&nin, 4) || nin != kFeatures) return false;
        mean.resize ((size_t) nin); stdv.resize ((size_t) nin);
        if (! rd (mean.data(), 4 * (size_t) nin) || ! rd (stdv.data(), 4 * (size_t) nin)) return false;
        layers.clear();
        for (int l = 0; l < nl; ++l)
        {
            Layer L; int32_t a = 0, b = 0;
            if (! rd (&a, 4) || ! rd (&b, 4) || a <= 0 || b <= 0) return false;
            L.in = a; L.out = b; L.w.resize ((size_t) a * b); L.b.resize ((size_t) b);
            if (! rd (L.w.data(), 4 * L.w.size()) || ! rd (L.b.data(), 4 * L.b.size())) return false;
            layers.push_back (std::move (L));
        }
        return layers.back().out == kGenes;
    }
    bool ready() const { return ! layers.empty(); }

    // the guessed genes for a sound
    Patch guess (const Target& t) const
    {
        Patch p;
        std::vector<float> x, y;
        features (t, x);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (x[i] - mean[i]) / stdv[i];
        for (size_t l = 0; l < layers.size(); ++l)
        {
            const auto& L = layers[l];
            y.assign ((size_t) L.out, 0.0f);
            for (int o = 0; o < L.out; ++o)
            {
                const float* w = L.w.data() + (size_t) o * L.in;
                float acc = L.b[(size_t) o];
                for (int i = 0; i < L.in; ++i) acc += w[i] * x[(size_t) i];
                y[(size_t) o] = l + 1 < layers.size() ? std::max (0.0f, acc) : 1.0f / (1.0f + std::exp (-acc));
            }
            x.swap (y);
        }
        for (int g = 0; g < kGenes; ++g) p.g[(size_t) g] = std::clamp (x[(size_t) g], 0.0f, 1.0f);
        p.g[gFine] = 0.5f;
        p.root = t.root;
        return p;
    }

private:
    struct Layer { int in = 0, out = 0; std::vector<float> w, b; };
    std::vector<Layer> layers;
    std::vector<float> mean, stdv;
};

}} // namespace poly::net
