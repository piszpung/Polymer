// Dsp.h - small DSP building blocks shared by the Polymer engine (no JUCE dependency).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#if defined (_M_X64) || defined (__x86_64__) || defined (_M_IX86) || defined (__i386__)
 #include <xmmintrin.h>
 #define POLY_SSE 1
#endif

#if defined (_WIN32)
extern "C" __declspec (dllimport) void* __stdcall GetCurrentThread();          // (the same declarations as in windows.h, without all of it)
extern "C" __declspec (dllimport) int __stdcall SetThreadPriority (void*, int);
#elif defined (__APPLE__)
 #include <pthread/qos.h>
#endif
namespace poly
{

constexpr double kPi = 3.14159265358979323846;

// While this lives, the thread treats denormal numbers as zero. Decaying envelopes and filters end up there and every
// operation on them is ~100x slower: without it the search threads lost half their time. (The audio thread has JUCE's.)
struct NoDenormals
{
   #if POLY_SSE
    unsigned old = _mm_getcsr();
    NoDenormals() { _mm_setcsr (old | 0x8040u); }
    ~NoDenormals() { _mm_setcsr (old); }
   #elif defined (__aarch64__)
    uint64_t old = 0;
    NoDenormals() { __asm__ __volatile__ ("mrs %0, fpcr" : "=r" (old)); const uint64_t v = old | (1ull << 24); __asm__ __volatile__ ("msr fpcr, %0" : : "r" (v)); }
    ~NoDenormals() { __asm__ __volatile__ ("msr fpcr, %0" : : "r" (old)); }
   #else
    NoDenormals() {}
    ~NoDenormals() {}
   #endif
    NoDenormals (const NoDenormals&) = delete;
    NoDenormals& operator= (const NoDenormals&) = delete;
};

// ---------------------------------------------------------------------------------
// Minimal radix-2 complex FFT (split real/imag arrays)
// ---------------------------------------------------------------------------------
class FFT
{
public:
    void init (int n)
    {
        N = n;
        int lg = 0;
        while ((1 << lg) < n) ++lg;
        cosT.assign ((size_t) n / 2, 0.0f);
        sinT.assign ((size_t) n / 2, 0.0f);
        for (int k = 0; k < n / 2; ++k)
        {
            const double a = -2.0 * kPi * k / n;
            cosT[(size_t) k] = (float) std::cos (a);
            sinT[(size_t) k] = (float) std::sin (a);
        }
        rev.assign ((size_t) n, 0);
        for (int i = 1; i < n; ++i)
            rev[(size_t) i] = (rev[(size_t) (i >> 1)] >> 1) | ((i & 1) << (lg - 1));
    }

    // forward transform, in place
    void forward (float* re, float* im) const
    {
        for (int i = 0; i < N; ++i)
        {
            const int j = rev[(size_t) i];
            if (j > i) { std::swap (re[i], re[j]); std::swap (im[i], im[j]); }
        }
        for (int size = 2; size <= N; size <<= 1)
        {
            const int half = size >> 1, step = N / size;
            for (int start = 0; start < N; start += size)
                for (int k = 0; k < half; ++k)
                {
                    const float wr = cosT[(size_t) (k * step)], wi = sinT[(size_t) (k * step)];
                    const int a = start + k, b = a + half;
                    const float tr = re[b] * wr - im[b] * wi;
                    const float ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti;
                    re[a] += tr;        im[a] += ti;
                }
        }
    }

    // inverse transform (scaled by 1/N), in place; uses the swap trick
    void inverse (float* re, float* im) const
    {
        forward (im, re);
        const float s = 1.0f / (float) N;
        for (int i = 0; i < N; ++i) { re[i] *= s; im[i] *= s; }
    }

    int size() const { return N; }

private:
    int N = 0;
    std::vector<float> cosT, sinT;
    std::vector<int> rev;
};

// Kaiser window, x = -1 .. 1
inline double kaiser (double x, double beta)
{
    auto i0 = [] (double v) { double s = 1.0, t = 1.0; for (int k = 1; k < 30; ++k) { t *= (v / (2.0 * k)) * (v / (2.0 * k)); s += t; } return s; };
    return std::fabs (x) >= 1.0 ? 0.0 : i0 (beta * std::sqrt (1.0 - x * x)) / i0 (beta);
}

// Resampling with a low-pass (windowed sinc), so nothing above the new Nyquist frequency folds back into the sound.
inline std::vector<float> resampleClean (const std::vector<float>& in, double from, double to)
{
    const int n = (int) in.size();
    if (n < 2 || std::fabs (from - to) < 1.0e-6) return in;
    const double ratio = from / to, fc = 0.5 * 0.94 * std::min (1.0, to / from);       // cutoff in cycles per input sample
    const int half = (int) std::ceil (20.0 / (2.0 * fc)), phases = 256;
    std::vector<float> table ((size_t) ((2 * half + 1) * (phases + 1)));
    for (int p = 0; p <= phases; ++p)
        for (int k = -half; k <= half; ++k)
        {
            const double d = k - (double) p / phases, a = 2.0 * kPi * fc * d;
            table[(size_t) (p * (2 * half + 1) + k + half)] = (float) (2.0 * fc * (std::fabs (d) < 1.0e-9 ? 1.0 : std::sin (a) / a) * kaiser (d / (half + 1), 7.0));
        }
    std::vector<float> out ((size_t) std::max (1, (int) std::floor ((n - 1) / ratio) + 1));
    for (size_t i = 0; i < out.size(); ++i)
    {
        const double pos = (double) i * ratio; const int c = (int) pos;
        const float* w = table.data() + (size_t) ((int) std::lround ((pos - c) * phases) * (2 * half + 1) + half);
        float acc = 0.0f;
        for (int k = std::max (-half, -c), e = std::min (half, n - 1 - c); k <= e; ++k) acc += in[(size_t) (c + k)] * w[k];
        out[i] = acc;
    }
    return out;
}

// 2x -> 1x, half-band low-pass (63 taps, every other one is zero). No allocation.
class Halver
{
public:
    static constexpr int kTaps = 63;
    Halver()
    {
        for (int k = 0; k < 16; ++k) { const int d = 2 * k + 1; h[k] = (float) (std::sin (kPi * d / 2.0) / (kPi * d) * kaiser (d / 32.0, 7.5)); }
        double s = 0.5; for (float v : h) s += 2.0 * v; for (auto& v : h) v = (float) (v * 0.5 / (s - 0.5));      // exactly 1 at DC
    }
    void reset() { std::fill (std::begin (z), std::end (z), 0.0f); w = 0; }
    float tick (float a, float b)
    {
        push (a); push (b);
        const float* c = z + w + kTaps - 1 - 31;                                       // the middle tap, 31 samples back
        float acc = 0.5f * c[0];
        for (int k = 0; k < 16; ++k) acc += h[k] * (c[2 * k + 1] + c[-(2 * k + 1)]);
        return acc;
    }
private:
    void push (float v) { z[w] = v; z[w + kTaps] = v; if (++w == kTaps) w = 0; }        // (written twice: the last kTaps samples are always in a row)
    float h[16] = {}, z[2 * kTaps] = {};
    int w = 0;
};

// Transparent below `knee`, smoothly saturates towards +-1.0 above it.
inline float softClip (float x, float knee = 0.7f)
{
    const float ax = std::fabs (x);
    if (ax <= knee) return x;
    const float y = knee + (1.0f - knee) * std::tanh ((ax - knee) / (1.0f - knee));
    return x < 0.0f ? -y : y;
}

// ---------------------------------------------------------------------------------
// Deterministic PRNG (xorshift64*): identical results on every platform / compiler,
// so a variation can be re-created from (parent, seed, chaos) alone.
// ---------------------------------------------------------------------------------
struct Rng
{
    uint64_t s;
    explicit Rng (uint64_t seed = 1) : s (seed * 0x9E3779B97F4A7C15ull + 0x1234567ull) { if (s == 0) s = 1; next(); next(); }
    uint64_t next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 0x2545F4914F6CDD1Dull; }
    float uni()                      { return (float) ((next() >> 40) * (1.0 / 16777216.0)); }   // [0,1)
    float range (float a, float b)   { return a + (b - a) * uni(); }
    int   below (int n)              { return n <= 1 ? 0 : std::min (n - 1, (int) (uni() * (float) n)); }
    bool  chance (float p)           { return uni() < p; }
    float sign()                     { return uni() < 0.5f ? -1.0f : 1.0f; }
};

// Background work steps aside for the host: its audio threads must never wait for a search.
inline void lowerThreadPriority()
{
   #if defined (_WIN32)
    SetThreadPriority (GetCurrentThread(), -1);                  // THREAD_PRIORITY_BELOW_NORMAL
   #elif defined (__APPLE__)
    pthread_set_qos_class_self_np (QOS_CLASS_UTILITY, 0);
   #endif
}
} // namespace poly
