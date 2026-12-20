// Synth.h - the synthesizer that Polymer's plants are made of (no JUCE dependency).
//
// A patch is a genome of kGenes numbers in 0..1 plus a root pitch (so note 60 plays the sample's pitch) and a level.
// Two morphing oscillators (sine > triangle > saw > square) with FM, a sub, filtered noise, a morphing
// state-variable filter (LP > BP > HP) with its own envelope, an amp ADSR, a pitch envelope, an LFO, drive and stereo width.
// The same Voice is used live (audio thread) and offline (Genopatch search, export), so what you hear is what was matched.
#pragma once

#include "Dsp.h"
#include <array>
#include <atomic>

namespace poly
{

enum Gene
{
    gOsc1Shape, gOsc2Shape, gOsc2Ratio, gOsc2Detune, gOscMix, gFmIndex, gFmDecay,
    gNoise, gNoiseTone, gSub,
    gCutoff, gReso, gFiltEnv, gFiltDecay, gFiltMode,
    gAttack, gDecay, gSustain, gRelease,
    gPitchEnv, gPitchDecay,
    gLfoRate, gLfoDepth, gDrive, gWidth, gFine,
    gString, gStringDecay, gStringTone, gHpCut,     // v7: a plucked-string resonator and a second (high-pass) filter
    gOsc3Level, gOsc3Ratio, gFormant, gVowel, gNoiseDecay,   // v9: a third oscillator, a vowel (formant) filter, a noise envelope
    kGenes
};
constexpr int kGenesV6 = gString;                    // projects saved by v6 have this many genes
constexpr int kGenesV7 = gOsc3Level;                 // ... and by v7 / v8

struct Patch
{
    std::array<float, kGenes> g {};
    float root = 0.0f;     // semitones added to every note (note 60 + root = the sample's pitch)
    float level = 1.0f;    // output gain (loudness-matched to the sample)

    Patch() { g.fill (0.5f); g[gOscMix] = 0.0f; g[gFmIndex] = 0.0f; g[gNoise] = 0.0f; g[gSub] = 0.0f; g[gCutoff] = 0.8f;
              g[gReso] = 0.1f; g[gFiltMode] = 0.0f; g[gAttack] = 0.05f; g[gSustain] = 0.7f; g[gRelease] = 0.3f; g[gLfoDepth] = 0.0f; g[gDrive] = 0.0f; g[gWidth] = 0.2f;
              g[gString] = 0.0f; g[gStringDecay] = 0.5f; g[gStringTone] = 0.6f; g[gHpCut] = 0.0f;
              g[gOsc3Level] = 0.0f; g[gOsc3Ratio] = 0.5f; g[gFormant] = 0.0f; g[gVowel] = 0.5f; g[gNoiseDecay] = 1.0f; }
};

// ---- gene -> physical value ----
namespace map
{
inline float expRange (float x, float lo, float hi) { return lo * std::pow (hi / lo, std::clamp (x, 0.0f, 1.0f)); }
inline float osc2Ratio (float x)
{
    static const float r[] = { 0.5f, 1.0f, 1.0f, 1.5f, 2.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f };
    const int n = (int) (sizeof r / sizeof r[0]);
    return r[std::clamp ((int) (x * (float) n), 0, n - 1)];
}
inline float detuneCents (float x) { return (x - 0.5f) * 60.0f; }
inline float fmIndex (float x)     { return 9.0f * x * x; }
inline float seconds (float x, float lo, float hi) { return expRange (x, lo, hi); }
inline float cutoffHz (float x)    { return expRange (x, 40.0f, 18000.0f); }
inline float pitchEnvSemis (float x) { const float c = (x - 0.5f) * 2.0f; return 36.0f * c * std::fabs (c); }   // fine near the middle
inline float lfoHz (float x)       { return expRange (x, 0.15f, 14.0f); }
}

// fast sine for phase in [0,1)
inline float fastSin (float p)
{
    float x = p - std::floor (p); x = x * 2.0f - 1.0f;                // -1..1 maps to -pi..pi
    const float y = 4.0f * x * (1.0f - std::fabs (x));                 // parabola (sin(pi x) with the sign flipped later)
    return -(y * (0.775f + 0.225f * std::fabs (y)));
}
inline float polyBlep (float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
// sine > triangle > saw > square
inline float morphOsc (float p, float dt, float shape)
{
    const float s = std::clamp (shape, 0.0f, 1.0f) * 3.0f;
    const int i = std::min (2, (int) s);
    const float f = s - (float) i;
    auto wave = [&] (int k)
    {
        switch (k)
        {
            case 0:  return fastSin (p);
            case 1:  return 4.0f * std::fabs (p - 0.5f) - 1.0f;
            case 2:  return 2.0f * p - 1.0f - polyBlep (p, dt);
            default: { float q = p + 0.5f; q -= std::floor (q); return (p < 0.5f ? 1.0f : -1.0f) + polyBlep (p, dt) - polyBlep (q, dt); }
        }
    };
    return f < 1.0e-3f ? wave (i) : wave (i) * (1.0f - f) + wave (i + 1) * f;
}

class Voice
{
public:
    bool active = false, held = false;
    int note = 60;
    uint64_t age = 0;

    void start (const Patch& patch, int midiNote, float velocity, double sampleRate, uint32_t seed)
    {
        sr = (float) sampleRate; note = midiNote; vel = 0.35f + 0.65f * velocity;
        active = true; held = true;
        ph1 = 0.0f; ph2 = 0.0f; ph2b = 0.25f; phs = 0.0f; ph3 = 0.1f; lfoPh = 0.0f;
        amp = 0.0f; stage = 0; fenv = 1.0f; penv = 1.0f; fmenv = 1.0f; exc = 1.0f; nenv = 1.0f;
        fa1L = fa2L = fb1L = fb2L = fa1R = fa2R = fb1R = fb2R = 0.0f;
        s1L = s2L = s1R = s2R = 0.0f; h1L = h2L = h1R = h2R = 0.0f; nz = 0.0f; rng = seed * 2654435761u + 1u;
        dc1 = dc2 = 0.0f; dcx1 = dcx2 = 0.0f;
        sbuf.fill (0.0f); sw = 0; sdamp = 0.0f;
        cur = target = (float) midiNote; glideStep = 0.0f;
        setPatch (patch);
    }

    // the derived values of a patch; can be called while the voice plays (live preview while a branch is dragged)
    void setPatch (const Patch& patch)
    {
        p = patch;
        const auto& g = p.g;
        const int midiNote = note;
        atkStep = 1.0f / std::max (1.0f, map::seconds (g[gAttack], 0.0008f, 2.5f) * sr);
        decCoef = coefFor (map::seconds (g[gDecay], 0.01f, 5.0f));
        relCoef = coefFor (map::seconds (g[gRelease], 0.008f, 4.0f));
        sus = g[gSustain] * g[gSustain];
        fDecCoef = coefFor (map::seconds (g[gFiltDecay], 0.005f, 3.0f));
        pDecCoef = coefFor (map::seconds (g[gPitchDecay], 0.002f, 1.2f));
        fmDecCoef = coefFor (map::seconds (g[gFmDecay], 0.005f, 4.0f) * (g[gFmDecay] > 0.97f ? 100.0f : 1.0f));
        fineSemis = map::detuneCents (g[gFine]) * 0.01f * 0.5f;
        baseHz = 440.0f * std::pow (2.0f, (cur + p.root - 69.0f + fineSemis) / 12.0f);
        (void) midiNote;
        ratio2 = map::osc2Ratio (g[gOsc2Ratio]);
        det2 = std::pow (2.0f, map::detuneCents (g[gOsc2Detune]) / 1200.0f);
        spread = std::pow (2.0f, (g[gWidth] * 18.0f) / 1200.0f);
        fm = map::fmIndex (g[gFmIndex]);
        mix2 = g[gOscMix];
        noise = g[gNoise] * g[gNoise];
        noiseG = 1.0f - std::exp (-6.2831853f * map::cutoffHz (0.25f + 0.75f * g[gNoiseTone]) / sr);
        sub = g[gSub];
        cutBase = map::cutoffHz (g[gCutoff]) * std::pow (2.0f, ((float) midiNote + p.root - 60.0f) / 24.0f);   // key tracking 50 %
        reso = 2.0f - 1.94f * g[gReso];
        fEnvOct = (g[gFiltEnv] - 0.5f) * 2.0f * 6.0f;
        mode = g[gFiltMode];
        pSemis = map::pitchEnvSemis (g[gPitchEnv]);
        lfoInc = map::lfoHz (g[gLfoRate]) / sr;
        lfoD = g[gLfoDepth] * g[gLfoDepth];
        drive = g[gDrive];
        driveG = 1.0f + 7.0f * drive * drive;
        driveN = 1.0f / std::tanh (driveG);
        width = g[gWidth];
        // string: decay time independent of the pitch; the excitation is the oscillators' first few ms
        strMix = g[gString];
        strDecay = map::seconds (g[gStringDecay], 0.05f, 8.0f);
        strDampG = 1.0f - std::exp (-6.2831853f * map::expRange (g[gStringTone], 600.0f, 0.45f * sr) / sr);
        excCoef = coefFor (0.004f + 0.05f * (1.0f - g[gStringTone]));
        hpG = std::tan (3.14159265f * std::min (map::expRange (g[gHpCut], 15.0f, 6000.0f), 0.45f * sr) / sr);
        // third oscillator: its own interval, slightly detuned the other way
        osc3 = g[gOsc3Level] * g[gOsc3Level];
        ratio3 = map::osc2Ratio (g[gOsc3Ratio]) / det2;
        // noise envelope (gene 1 = the noise lasts as long as the note)
        noiseDecCoef = g[gNoiseDecay] > 0.97f ? 1.0f : coefFor (map::seconds (g[gNoiseDecay], 0.004f, 3.0f));
        // vowel filter: two resonances morphing U > O > A > E > I
        formant = g[gFormant];
        {
            static const float f1[] = { 325.0f, 450.0f, 800.0f, 400.0f, 290.0f }, f2[] = { 700.0f, 800.0f, 1150.0f, 2100.0f, 2300.0f };
            const float v = std::clamp (g[gVowel], 0.0f, 1.0f) * 4.0f; const int i = std::min (3, (int) v); const float t = v - (float) i;
            const float F1 = f1[i] + (f1[i + 1] - f1[i]) * t, F2 = f2[i] + (f2[i + 1] - f2[i]) * t;
            fg1 = std::tan (3.14159265f * std::min (F1, 0.45f * sr) / sr); fg2 = std::tan (3.14159265f * std::min (F2, 0.45f * sr) / sr);
        }
    }

    void release() { held = false; if (stage < 3) stage = 3; }
    // legato: slide to `midiNote` in `seconds` (constant time); the envelopes keep going
    void glideTo (int midiNote, float seconds)
    {
        note = midiNote; target = (float) midiNote;
        glideStep = std::fabs (target - cur) / std::max (1.0f, seconds * sr);
    }
    void kill (float seconds) { held = false; stage = 3; relCoef = coefFor (seconds); }

    // adds n samples into L / R
    void render (float* L, float* R, int n, float pitchBendSemis)
    {
        if (! active) return;
        const float bendR = std::pow (2.0f, pitchBendSemis / 12.0f);
        float cutMod = 1.0f, freqMod = 1.0f;
        for (int i = 0; i < n; ++i)
        {
            // control rate every 16 samples
            if ((ctl++ & 15) == 0)
            {
                if (cur != target)
                {
                    const float d = target - cur, st = glideStep * 16.0f;
                    cur = std::fabs (d) <= st ? target : cur + (d > 0 ? st : -st);
                    baseHz = 440.0f * std::pow (2.0f, (cur + p.root - 69.0f + fineSemis) / 12.0f);
                }
                const float lfo = fastSin (lfoPh);
                freqMod = std::pow (2.0f, (pSemis * penv + lfo * lfoD * 0.6f) / 12.0f) * bendR;
                float fc = cutBase * std::pow (2.0f, fEnvOct * fenv + lfo * lfoD * 2.0f);
                fc = std::clamp (fc, 20.0f, 0.45f * sr);
                svfG = std::tan (3.14159265f * fc / sr);
                cutMod = fc;
                if (strMix > 0.001f) strFb = std::pow (0.001f, 1.0f / std::max (1.0f, baseHz * freqMod * strDecay));   // -60 dB after strDecay s
            }
            lfoPh += lfoInc; if (lfoPh >= 1.0f) lfoPh -= 1.0f;

            // envelopes
            switch (stage)
            {
                case 0: amp += atkStep; if (amp >= 1.0f) { amp = 1.0f; stage = 1; } break;
                case 1: amp = sus + (amp - sus) * decCoef; if (! held) stage = 3; break;
                default: amp *= relCoef; if (amp < 1.0e-4f) { active = false; return; } break;
            }
            fenv *= fDecCoef; penv *= pDecCoef; fmenv *= fmDecCoef; nenv *= noiseDecCoef;

            const float f1 = baseHz * freqMod;
            const float dt1 = std::min (0.45f, f1 / sr);
            const float f2 = f1 * ratio2 * det2;
            const float dt2a = std::min (0.45f, f2 * spread / sr), dt2b = std::min (0.45f, f2 / spread / sr);

            // osc 2 (two detuned copies for the stereo width) and FM into osc 1
            const float o2a = morphOsc (ph2, dt2a, p.g[gOsc2Shape]), o2b = morphOsc (ph2b, dt2b, p.g[gOsc2Shape]);
            const float mod = fastSin (ph2) * fm * fmenv;
            float q1 = ph1 + mod * 0.159f; q1 -= std::floor (q1);
            const float o1 = morphOsc (q1, dt1, p.g[gOsc1Shape]);
            const float sb = fastSin (phs);
            rng = rng * 1664525u + 1013904223u;
            const float wn = (float) (rng >> 8) * (1.0f / 8388608.0f) - 1.0f;
            nz += (wn - nz) * noiseG;

            float base = o1 * (1.0f - 0.6f * mix2) + sb * sub * 0.8f + nz * noise * 2.2f * nenv;
            if (osc3 > 1.0e-4f)
            {
                const float dt3 = std::min (0.45f, f1 * ratio3 / sr);
                base += morphOsc (ph3, dt3, p.g[gOsc1Shape]) * osc3 * 0.7f;
                ph3 += dt3; if (ph3 >= 1.0f) ph3 -= 1.0f;
            }
            if (strMix > 0.001f)
            {
                // Karplus-Strong style: the oscillators excite a tuned delay loop for a few ms, then it rings on its own
                exc *= excCoef;
                const float in = (base + o2a * mix2 * 0.8f) * exc;
                const float period = std::clamp (sr / f1, 2.0f, (float) kStrMax - 3.0f);
                float rp = (float) sw - period; if (rp < 0.0f) rp += (float) kStrMax;
                const int i0 = (int) rp; const float fr = rp - (float) i0;
                const float y = sbuf[(size_t) i0] + (sbuf[(size_t) ((i0 + 1) & (kStrMax - 1))] - sbuf[(size_t) i0]) * fr;
                sdamp += (y - sdamp) * strDampG;
                sbuf[(size_t) sw] = std::clamp (in + sdamp * strFb, -4.0f, 4.0f);
                sw = (sw + 1) & (kStrMax - 1);
                base = base * (1.0f - strMix) + sdamp * strMix * 1.6f;
            }
            float xl = base + o2a * mix2 * 0.8f * (1.0f - strMix), xr = base + o2b * mix2 * 0.8f * (1.0f - strMix);
            xl = filter (xl, s1L, s2L); xr = filter (xr, s1R, s2R);
            if (p.g[gHpCut] > 0.01f) { xl = highpass (xl, h1L, h2L); xr = highpass (xr, h1R, h2R); }
            if (formant > 0.01f)
            {
                xl += formant * (vowel (xl, fa1L, fa2L, fb1L, fb2L) - xl);
                xr += formant * (vowel (xr, fa1R, fa2R, fb1R, fb2R) - xr);
            }
            if (drive > 0.01f) { xl = std::tanh (xl * driveG) * driveN; xr = std::tanh (xr * driveG) * driveN; }
            // DC blocker (asymmetric drive, sub)
            const float yl = xl - dcx1 + 0.995f * dc1; dcx1 = xl; dc1 = yl;
            const float yr = xr - dcx2 + 0.995f * dc2; dcx2 = xr; dc2 = yr;
            const float m = 0.5f * (yl + yr), sd = 0.5f * (yl - yr) * (0.4f + 1.6f * width);
            const float g = amp * vel * p.level * 0.35f;
            L[i] += (m + sd) * g; R[i] += (m - sd) * g;

            ph1 += dt1; if (ph1 >= 1.0f) ph1 -= 1.0f;
            ph2 += dt2a; if (ph2 >= 1.0f) ph2 -= 1.0f;
            ph2b += dt2b; if (ph2b >= 1.0f) ph2b -= 1.0f;
            phs += dt1 * 0.5f; if (phs >= 1.0f) phs -= 1.0f;
        }
        (void) cutMod;
        if (! std::isfinite (s1L + s2L + s1R + s2R)) { active = false; }   // never let a bad state ring forever
    }

    float level() const { return amp; }

private:
    float coefFor (float seconds) const { return std::exp (-6.9f / std::max (1.0f, seconds * sr)); }   // -60 dB after `seconds`

    // TPT state variable filter, morphing LP > BP > HP
    float filter (float x, float& s1, float& s2) const
    {
        const float g = svfG, k = reso;
        const float hp = (x - (g + k) * s1 - s2) / (1.0f + g * (g + k));
        const float bp = g * hp + s1; s1 = g * hp + bp;
        const float lp = g * bp + s2; s2 = g * bp + lp;
        const float m = mode * 2.0f;
        if (m < 1.0f) return lp * (1.0f - m) + bp * k * m;
        return bp * k * (2.0f - m) + hp * (m - 1.0f);
    }

    // second filter: 12 dB high-pass (gene 0 = off)
    float highpass (float x, float& s1, float& s2) const
    {
        const float g = hpG, k = 1.41f;
        const float hp = (x - (g + k) * s1 - s2) / (1.0f + g * (g + k));
        const float bp = g * hp + s1; s1 = g * hp + bp;
        const float lp = g * bp + s2; s2 = g * bp + lp;
        return hp;
    }

    // two band-passes at the vowel's formants (Q about 6), level-matched
    float vowel (float x, float& a1, float& a2, float& b1, float& b2) const
    {
        auto bp = [] (float in, float g, float& s1, float& s2)
        {
            const float k = 0.17f;
            const float hp = (in - (g + k) * s1 - s2) / (1.0f + g * (g + k));
            const float b = g * hp + s1; s1 = g * hp + b;
            const float l = g * b + s2; s2 = g * b + l;
            return b * k;
        };
        return (bp (x, fg1, a1, a2) * 1.0f + bp (x, fg2, b1, b2) * 0.7f) * 3.2f;
    }
    float osc3 = 0.0f, ratio3 = 1.0f, ph3 = 0.0f, noiseDecCoef = 1.0f, nenv = 1.0f, formant = 0.0f, fg1 = 0.05f, fg2 = 0.1f;
    float fa1L = 0, fa2L = 0, fb1L = 0, fb2L = 0, fa1R = 0, fa2R = 0, fb1R = 0, fb2R = 0;

    static constexpr int kStrMax = 8192;
    std::array<float, kStrMax> sbuf {};
    int sw = 0;
    float sdamp = 0.0f, strFb = 0.99f, exc = 1.0f, excCoef = 0.99f, strMix = 0.0f, strDecay = 1.0f, strDampG = 0.5f, hpG = 0.01f;
    float h1L = 0, h2L = 0, h1R = 0, h2R = 0;

    float cur = 60.0f, target = 60.0f, glideStep = 0.0f, fineSemis = 0.0f;

    Patch p;
    float sr = 44100.0f, vel = 1.0f;
    float ph1 = 0, ph2 = 0, ph2b = 0, phs = 0, lfoPh = 0;
    float amp = 0, fenv = 1, penv = 1, fmenv = 1;
    int stage = 0; uint32_t ctl = 0;
    float s1L = 0, s2L = 0, s1R = 0, s2R = 0, nz = 0, dc1 = 0, dc2 = 0, dcx1 = 0, dcx2 = 0;
    uint32_t rng = 1;
    float atkStep = 1, decCoef = 0.99f, relCoef = 0.99f, sus = 0.5f, fDecCoef = 0.99f, pDecCoef = 0.99f, fmDecCoef = 0.99f;
    float baseHz = 261.6f, ratio2 = 1, det2 = 1, spread = 1, fm = 0, mix2 = 0, noise = 0, noiseG = 0.1f, sub = 0;
    float cutBase = 8000, reso = 1.4f, fEnvOct = 0, mode = 0, pSemis = 0, lfoInc = 0, lfoD = 0, drive = 0, driveG = 1, driveN = 1, width = 0;
    float svfG = 0.5f;
};

// Renders `patch` offline: note held for `holdSamples`, then released; `total` samples in all. Output is stereo.
inline void renderPatch (const Patch& patch, double sr, int note, int holdSamples, int total, std::vector<float>& L, std::vector<float>& R, uint32_t seed = 7)
{
    L.assign ((size_t) total, 0.0f); R.assign ((size_t) total, 0.0f);
    Voice v; v.start (patch, note, 0.9f, sr, seed);
    int pos = 0;
    while (pos < total && v.active)
    {
        if (pos >= holdSamples && v.held) v.release();
        const int chunk = std::min (256, total - pos);
        const int upTo = (v.held && pos < holdSamples) ? std::min (chunk, holdSamples - pos) : chunk;
        v.render (L.data() + pos, R.data() + pos, upTo, 0.0f);
        pos += upTo;
    }
}

// A patch the audio thread can read while the editor writes it (each gene is its own atomic; a torn read only mixes two patches)
struct SharedPatch
{
    std::array<std::atomic<float>, kGenes> g;
    std::atomic<float> root { 0.0f }, level { 1.0f };
    SharedPatch() { for (auto& x : g) x.store (0.5f); }
    void store (const Patch& p) { for (int i = 0; i < kGenes; ++i) g[(size_t) i].store (p.g[(size_t) i], std::memory_order_relaxed); root.store (p.root); level.store (p.level); }
    Patch load() const { Patch p; for (int i = 0; i < kGenes; ++i) p.g[(size_t) i] = g[(size_t) i].load (std::memory_order_relaxed); p.root = root.load(); p.level = level.load(); return p; }
};

// Polyphonic synth for the audio thread (no allocation).
class SynthEngine
{
public:
    static constexpr int kVoices = 12;
    void prepare (double rate) { sr = rate; allOff(); }
    void allOff() { for (auto& v : voices) v.active = false; }
    // returns the voice index (for releasing an audition note later)
    int noteOn (const Patch& p, int note, float velocity)
    {
        int vi = -1;
        for (int i = 0; i < kVoices; ++i) if (! voices[(size_t) i].active) { vi = i; break; }
        if (vi < 0) { vi = 0; for (int i = 1; i < kVoices; ++i) if (voices[(size_t) i].age < voices[(size_t) vi].age) vi = i; }
        auto& v = voices[(size_t) vi];
        v.start (p, note, velocity, sr, (uint32_t) ++counter);
        v.age = counter;
        return vi;
    }
    void releaseVoice (int i, uint64_t age) { if (i >= 0 && i < kVoices && voices[(size_t) i].active && voices[(size_t) i].age == age) voices[(size_t) i].release(); }
    void retuneVoice (int i, uint64_t age, const Patch& p) { if (i >= 0 && i < kVoices && voices[(size_t) i].active && voices[(size_t) i].age == age) voices[(size_t) i].setPatch (p); }
    uint64_t ageOf (int i) const { return i >= 0 && i < kVoices ? voices[(size_t) i].age : 0; }
    void noteOff (int note) { for (auto& v : voices) if (v.active && v.held && v.note == note) v.release(); }
    // legato: the newest held voice slides to `note`
    void glideTo (int note, float seconds)
    {
        Voice* v = nullptr;
        for (auto& c : voices) if (c.active && c.held && (v == nullptr || c.age > v->age)) v = &c;
        if (v) v->glideTo (note, seconds);
    }
    void releaseAll() { for (auto& v : voices) if (v.active) v.release(); }
    void fadeAll() { for (auto& v : voices) if (v.active) v.kill (0.02f); }
    void setPitchBend (float semis) { bend = semis; }
    void render (float* L, float* R, int n) { for (auto& v : voices) if (v.active) v.render (L, R, n, bend); }
    int activeVoices() const { int c = 0; for (auto& v : voices) c += v.active ? 1 : 0; return c; }
private:
    std::array<Voice, kVoices> voices;
    double sr = 44100.0;
    float bend = 0.0f;
    uint64_t counter = 0;
};

} // namespace poly
