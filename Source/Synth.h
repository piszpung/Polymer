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

// Which voice a patch was made for. 1 = up to v11 (its sound depended on the sample rate); 2 = v12: the same sound at every
// rate, the string in tune, cleaner FM and drive. Saved with every branch, so old projects keep sounding exactly as they did.
constexpr int kVoiceRev = 2;

struct Patch
{
    std::array<float, kGenes> g {};
    float root = 0.0f;     // semitones added to every note (note 60 + root = the sample's pitch)
    float level = 1.0f;    // output gain (loudness-matched to the sample)
    int   rev = kVoiceRev;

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

// floor for small numbers (std::floor is a library call on plain SSE2)
inline float floorSmall (float x) { const float t = (float) (int) x; return t > x ? t - 1.0f : t; }
// tanh, error below 1e-4 (one division instead of a library call)
inline float fastTanh (float x)
{
    x = std::clamp (x, -4.97f, 4.97f);
    const float s = x * x;
    return x * (135135.0f + s * (17325.0f + s * (378.0f + s))) / (135135.0f + s * (62370.0f + s * (3150.0f + s * 28.0f)));
}
// fast sine for phase in [0,1)
inline float fastSin (float p)
{
    float x = p * 2.0f - 1.0f;                                         // -1..1 maps to -pi..pi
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
            default: { float q = p + 0.5f; if (q >= 1.0f) q -= 1.0f; return (p < 0.5f ? 1.0f : -1.0f) + polyBlep (p, dt) - polyBlep (q, dt); }
        }
    };
    return f < 1.0e-3f ? wave (i) : wave (i) * (1.0f - f) + wave (i + 1) * f;
}

class Voice
{
public:
    bool active = false, held = false;
    bool stolen = false;         // fading out quickly because its place was needed
    bool sustained = false;      // the key is up, the sustain pedal holds it
    int note = 60;
    uint64_t age = 0;

    void start (const Patch& patch, int midiNote, float velocity, double sampleRate, uint32_t seed)
    {
        sr = (float) sampleRate; note = midiNote; vel = 0.35f + 0.65f * velocity;
        active = true; held = true;
        st = State(); st.rng = seed * 2654435761u + 1u;
        stage = 0; stolen = sustained = false;
        sbuf.fill (0.0f); sw = 0;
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
        // rev 1: white noise is spread up to half the sample rate, so the same patch hissed 3-4 dB quieter at 44.1 / 48 kHz than
        // at 22.05 kHz, where the Alembic matches it; and the DC blocker cut the sub more, the higher the rate
        const bool v2 = p.rev >= 2;
        noiseLevel = noise * 2.2f * (v2 ? std::sqrt (sr / 22050.0f) : 1.0f);
        dcR = v2 ? std::exp (-6.2831853f * 10.0f / sr) : 0.995f;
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
        strDampG = 1.0f - std::exp (-6.2831853f * map::expRange (g[gStringTone], 600.0f, v2 ? 9922.5f : 0.45f * sr) / sr);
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
        const bool v2 = p.rev >= 2;
        const float bendR = std::pow (2.0f, pitchBendSemis / 12.0f);
        const float shape1 = p.g[gOsc1Shape], shape2 = p.g[gOsc2Shape], gain = vel * p.level * 0.35f, side = 0.4f + 1.6f * width;
        const bool useHp = p.g[gHpCut] > 0.01f, useVowel = formant > 0.01f, useDrive = drive > 0.01f, useString = strMix > 0.001f, useOsc3 = osc3 > 1.0e-4f;
        const Svf hpF (hpG, 1.41f), vow1 (fg1, 0.17f), vow2 (fg2, 0.17f);
        Svf lpF (svfG, reso);
        State s = st;                 // a local copy: the compiler can keep it in registers while L / R are written
        for (int i = 0; i < n; ++i)
        {
            // control rate every 16 samples
            if ((ctl++ & 15) == 0 || i == 0)
            {
                if (cur != target)
                {
                    const float d = target - cur, stp = glideStep * 16.0f;
                    cur = std::fabs (d) <= stp ? target : cur + (d > 0 ? stp : -stp);
                    baseHz = 440.0f * std::pow (2.0f, (cur + p.root - 69.0f + fineSemis) / 12.0f);
                }
                const float lfo = fastSin (s.lfoPh);
                freqMod = std::pow (2.0f, (pSemis * s.penv + lfo * lfoD * 0.6f) / 12.0f) * bendR;
                const float fc = std::clamp (cutBase * std::pow (2.0f, fEnvOct * s.fenv + lfo * lfoD * 2.0f), 20.0f, 0.45f * sr);
                svfG = std::tan (3.14159265f * fc / sr);
                lpF = Svf (svfG, reso);
                if (useString)
                {
                    const float f = baseHz * freqMod;
                    strFb = std::pow (0.001f, 1.0f / std::max (1.0f, f * strDecay));   // -60 dB after strDecay s
                    strLag = 0.0f;
                    if (v2)
                    {   // the damping filter delays the loop, which made the string flat (up to a semitone): take that out of the delay line
                        const float w = 6.2831853f * std::min (0.45f, f / sr), a = 1.0f - strDampG;
                        strLag = std::atan2 (a * std::sin (w), 1.0f - a * std::cos (w)) / w;
                    }
                }
            }
            s.lfoPh += lfoInc; if (s.lfoPh >= 1.0f) s.lfoPh -= 1.0f;

            // envelopes
            switch (stage)
            {
                case 0: s.amp += atkStep; if (s.amp >= 1.0f) { s.amp = 1.0f; stage = 1; } break;
                case 1: s.amp = sus + (s.amp - sus) * decCoef; if (! held) stage = 3; break;
                default: s.amp *= relCoef; if (s.amp < 1.0e-4f) { active = false; st = s; return; } break;
            }
            s.fenv *= fDecCoef; s.penv *= pDecCoef; s.fmenv *= fmDecCoef; s.nenv *= noiseDecCoef;

            const float f1 = baseHz * freqMod;
            const float dt1 = std::min (0.45f, f1 / sr);
            const float f2 = f1 * ratio2 * det2;
            const float dt2a = std::min (0.45f, f2 * spread / sr), dt2b = std::min (0.45f, f2 / spread / sr);

            // osc 2 (two detuned copies for the stereo width) and FM into osc 1
            const float o2a = morphOsc (s.ph2, dt2a, shape2), o2b = morphOsc (s.ph2b, dt2b, shape2);
            const float mod = fastSin (s.ph2) * fm * s.fmenv * 0.159f;
            float q1 = s.ph1 + mod; q1 -= floorSmall (q1);
            // the edges of the saw / square are smoothed over one sample of phase: under FM that is the momentary speed, not the note's
            const float dtq = v2 ? std::clamp (std::fabs (dt1 + mod - s.lastMod), 1.0e-5f, 0.45f) : dt1;
            s.lastMod = mod;
            const float o1 = morphOsc (q1, dtq, shape1);
            const float sb = fastSin (s.phs);
            s.rng = s.rng * 1664525u + 1013904223u;
            const float wn = (float) (s.rng >> 8) * (1.0f / 8388608.0f) - 1.0f;
            s.nz += (wn - s.nz) * noiseG;

            float base = o1 * (1.0f - 0.6f * mix2) + sb * sub * 0.8f + s.nz * noiseLevel * s.nenv;
            if (useOsc3)
            {
                const float dt3 = std::min (0.45f, f1 * ratio3 / sr);
                base += morphOsc (s.ph3, dt3, shape1) * osc3 * 0.7f;
                s.ph3 += dt3; if (s.ph3 >= 1.0f) s.ph3 -= 1.0f;
            }
            if (useString)
            {
                // Karplus-Strong style: the oscillators excite a tuned delay loop for a few ms, then it rings on its own
                s.exc *= excCoef;
                const float in = (base + o2a * mix2 * 0.8f) * s.exc;
                const float period = std::clamp (sr / f1 - strLag, 2.0f, (float) kStrMax - 3.0f);
                float rp = (float) sw - period; if (rp < 0.0f) rp += (float) kStrMax;
                const int i0 = (int) rp; const float fr = rp - (float) i0;
                const float y = sbuf[(size_t) i0] + (sbuf[(size_t) ((i0 + 1) & (kStrMax - 1))] - sbuf[(size_t) i0]) * fr;
                s.sdamp += (y - s.sdamp) * strDampG;
                sbuf[(size_t) sw] = std::clamp (in + s.sdamp * strFb, -4.0f, 4.0f);
                sw = (sw + 1) & (kStrMax - 1);
                base = base * (1.0f - strMix) + s.sdamp * strMix * 1.6f;
            }
            const float o2g = mix2 * 0.8f * (1.0f - strMix);
            float x[2] = { base + o2a * o2g, base + o2b * o2g }, y[2];
            for (int c = 0; c < 2; ++c)
            {
                Chan& h = s.ch[c];
                float v = lpF.morph (x[c], h.s1, h.s2, mode);
                if (useHp) v = hpF.hp (v, h.h1, h.h2);
                if (useVowel) v += formant * ((vow1.bp (v, h.a1, h.a2) * 0.17f + vow2.bp (v, h.b1, h.b2) * 0.17f * 0.7f) * 3.2f - v);
                if (useDrive) v = (v2 ? fastTanh (v * driveG) : std::tanh (v * driveG)) * driveN;
                y[c] = v - h.dcx + dcR * h.dc; h.dcx = v; h.dc = y[c];          // DC blocker (asymmetric drive, sub)
            }
            const float m = 0.5f * (y[0] + y[1]), sd = 0.5f * (y[0] - y[1]) * side, g = s.amp * gain;
            L[i] += (m + sd) * g; R[i] += (m - sd) * g;

            s.ph1 += dt1; if (s.ph1 >= 1.0f) s.ph1 -= 1.0f;
            s.ph2 += dt2a; if (s.ph2 >= 1.0f) s.ph2 -= 1.0f;
            s.ph2b += dt2b; if (s.ph2b >= 1.0f) s.ph2b -= 1.0f;
            s.phs += dt1 * 0.5f; if (s.phs >= 1.0f) s.phs -= 1.0f;
        }
        st = s;
        if (! std::isfinite (s.ch[0].s1 + s.ch[0].s2 + s.ch[1].s1 + s.ch[1].s2)) active = false;   // never let a bad state ring forever
    }
    float level() const { return st.amp; }
    bool runsAt (double rate) const { return std::fabs ((double) sr - rate) < 1.0; }

private:
    float coefFor (float seconds) const { return std::exp (-6.9f / std::max (1.0f, seconds * sr)); }   // -60 dB after `seconds`

    // TPT state variable filter (its division is done once, when the cutoff changes)
    struct Svf
    {
        float g, k, d;
        Svf (float g_, float k_) : g (g_), k (k_), d (1.0f / (1.0f + g_ * (g_ + k_))) {}
        void tick (float x, float& s1, float& s2, float& lp, float& bp, float& hp) const
        {
            hp = (x - (g + k) * s1 - s2) * d;
            bp = g * hp + s1; s1 = g * hp + bp;
            lp = g * bp + s2; s2 = g * bp + lp;
        }
        float morph (float x, float& s1, float& s2, float mode) const     // LP > BP > HP
        {
            float l, b, h; tick (x, s1, s2, l, b, h);
            const float m = mode * 2.0f;
            return m < 1.0f ? l * (1.0f - m) + b * k * m : b * k * (2.0f - m) + h * (m - 1.0f);
        }
        float hp (float x, float& s1, float& s2) const { float l, b, h; tick (x, s1, s2, l, b, h); return h; }
        float bp (float x, float& s1, float& s2) const { float l, b, h; tick (x, s1, s2, l, b, h); return b; }
    };

    struct Chan { float s1 = 0, s2 = 0, h1 = 0, h2 = 0, a1 = 0, a2 = 0, b1 = 0, b2 = 0, dc = 0, dcx = 0; };   // main filter, high-pass, two vowel bands, DC blocker
    struct State                                              // everything that changes from sample to sample
    {
        float ph1 = 0, ph2 = 0, ph2b = 0.25f, phs = 0, ph3 = 0.1f, lfoPh = 0, lastMod = 0;
        float amp = 0, fenv = 1, penv = 1, fmenv = 1, nenv = 1, exc = 1, nz = 0, sdamp = 0;
        uint32_t rng = 1;
        Chan ch[2];
    };
    State st;
    static constexpr int kStrMax = 8192;
    std::array<float, kStrMax> sbuf {};
    int sw = 0;
    float strFb = 0.99f, strLag = 0.0f, excCoef = 0.99f, strMix = 0.0f, strDecay = 1.0f, strDampG = 0.5f, hpG = 0.01f;

    float cur = 60.0f, target = 60.0f, glideStep = 0.0f, fineSemis = 0.0f;

    Patch p;
    float sr = 44100.0f, vel = 1.0f;
    int stage = 0; uint32_t ctl = 0;
    float atkStep = 1, decCoef = 0.99f, relCoef = 0.99f, sus = 0.5f, fDecCoef = 0.99f, pDecCoef = 0.99f, fmDecCoef = 0.99f, noiseDecCoef = 1.0f;
    float baseHz = 261.6f, freqMod = 1, ratio2 = 1, det2 = 1, spread = 1, fm = 0, mix2 = 0, noise = 0, noiseLevel = 0, noiseG = 0.1f, sub = 0, osc3 = 0, ratio3 = 1;
    float cutBase = 8000, reso = 1.4f, fEnvOct = 0, mode = 0, pSemis = 0, lfoInc = 0, lfoD = 0, drive = 0, driveG = 1, driveN = 1, width = 0, dcR = 0.995f;
    float formant = 0, fg1 = 0.05f, fg2 = 0.1f, svfG = 0.5f;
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

// New patches run at twice the host's rate when they are heard (live and in exported files): the edges of saws and squares,
// FM and the drive make overtones above the audible range that would fold back as harsh, out-of-key tones.
inline bool runsAt2x (const Patch& p, double sr) { return p.rev >= 2 && sr < 80000.0; }

// Renders `patch` offline exactly as the keys play it (exports). renderPatch() is the raw voice, for the search.
inline void renderPatchLive (const Patch& patch, double sr, int note, int holdSamples, int total, std::vector<float>& L, std::vector<float>& R, uint32_t seed = 7)
{
    const NoDenormals nd;
    if (! runsAt2x (patch, sr)) { renderPatch (patch, sr, note, holdSamples, total, L, R, seed); return; }
    std::vector<float> l, r;
    renderPatch (patch, 2.0 * sr, note, 2 * holdSamples, 2 * total, l, r, seed);
    L.resize ((size_t) total); R.resize ((size_t) total);
    Halver hl, hr;
    for (size_t i = 0; i < (size_t) total; ++i) { L[i] = hl.tick (l[2 * i], l[2 * i + 1]); R[i] = hr.tick (r[2 * i], r[2 * i + 1]); }
}
// A patch the audio thread can read while the editor writes it (each gene is its own atomic; a torn read only mixes two patches)
struct SharedPatch
{
    std::array<std::atomic<float>, kGenes> g;
    std::atomic<float> root { 0.0f }, level { 1.0f };
    std::atomic<int> rev { kVoiceRev };
    SharedPatch() { for (auto& x : g) x.store (0.5f); }
    void store (const Patch& p) { for (int i = 0; i < kGenes; ++i) g[(size_t) i].store (p.g[(size_t) i], std::memory_order_relaxed); root.store (p.root); level.store (p.level); rev.store (p.rev); }
    Patch load() const { Patch p; for (int i = 0; i < kGenes; ++i) p.g[(size_t) i] = g[(size_t) i].load (std::memory_order_relaxed); p.root = root.load(); p.level = level.load(); p.rev = rev.load(); return p; }
};

// Polyphonic synth for the audio thread (no allocation).
class SynthEngine
{
public:
    static constexpr int kVoices = 12, kSpare = 4;      // notes at once; places where a stolen note fades out in a few ms
    void prepare (double rate) { sr = rate; pedal = false; allOff(); }
    void allOff() { for (auto& v : voices) v.active = false; hl.reset(); hr.reset(); tail = 0; }
    // returns the voice index (for releasing an audition note later)
    int noteOn (const Patch& p, int note, float velocity)
    {
        int playing = 0, oldest = -1;
        auto older = [this] (int a, int b) { return b < 0 || voices[(size_t) a].age < voices[(size_t) b].age; };
        for (int i = 0; i < kTotal; ++i)
            if (const auto& v = voices[(size_t) i]; v.active && ! v.stolen)
            {
                ++playing;       // a released note goes before a held one, then the oldest
                if (oldest < 0 || (! v.held && voices[(size_t) oldest].held) || (v.held == voices[(size_t) oldest].held && older (i, oldest))) oldest = i;
            }
        if (playing >= kVoices) { voices[(size_t) oldest].stolen = true; voices[(size_t) oldest].kill (0.004f); }
        int vi = -1;
        for (int i = 0; i < kTotal; ++i) if (! voices[(size_t) i].active) { vi = i; break; }
        if (vi < 0) for (int i = 0; i < kTotal; ++i) if (voices[(size_t) i].stolen && older (i, vi)) vi = i;
        auto& v = voices[(size_t) vi];
        v.start (p, note, velocity, runsAt2x (p, sr) ? 2.0 * sr : sr, (uint32_t) ++counter);
        v.age = counter;
        return vi;
    }
    void releaseVoice (int i, uint64_t age) { if (i >= 0 && i < kTotal && voices[(size_t) i].active && voices[(size_t) i].age == age) voices[(size_t) i].release(); }
    void retuneVoice (int i, uint64_t age, const Patch& p) { if (i >= 0 && i < kTotal && voices[(size_t) i].active && voices[(size_t) i].age == age) voices[(size_t) i].setPatch (p); }
    uint64_t ageOf (int i) const { return i >= 0 && i < kTotal ? voices[(size_t) i].age : 0; }
    void noteOff (int note) { for (auto& v : voices) if (v.active && v.held && ! v.sustained && v.note == note) { if (pedal) v.sustained = true; else v.release(); } }
    void setPedal (bool down)
    {
        pedal = down;
        if (! down) for (auto& v : voices) if (v.active && v.sustained) { v.sustained = false; v.release(); }
    }
    // legato: the newest held voice slides to `note`
    void glideTo (int note, float seconds)
    {
        Voice* v = nullptr;
        for (auto& c : voices) if (c.active && c.held && (v == nullptr || c.age > v->age)) v = &c;
        if (v) v->glideTo (note, seconds);
    }
    void releaseAll() { pedal = false; for (auto& v : voices) if (v.active) v.release(); }
    void fadeAll() { for (auto& v : voices) if (v.active) v.kill (0.02f); }
    void setPitchBend (float semis) { bend = semis; }
    void render (float* L, float* R, int n)
    {
        for (int pos = 0; pos < n; pos += kChunk)
        {
            const int m = std::min (kChunk, n - pos);
            bool any = false;
            for (auto& v : voices)
            {
                if (! v.active) continue;
                if (! v.runsAt (2.0 * sr)) { v.render (L + pos, R + pos, m, bend); continue; }
                if (! any) { any = true; std::fill (bl, bl + 2 * m, 0.0f); std::fill (br, br + 2 * m, 0.0f); }
                v.render (bl, br, 2 * m, bend);
            }
            if (any) tail = Halver::kTaps;                       // the filter rings on for a moment after the last note
            else if (tail > 0) { tail -= 2 * m; std::fill (bl, bl + 2 * m, 0.0f); std::fill (br, br + 2 * m, 0.0f); }
            else continue;
            for (int i = 0; i < m; ++i) { L[pos + i] += hl.tick (bl[2 * i], bl[2 * i + 1]); R[pos + i] += hr.tick (br[2 * i], br[2 * i + 1]); }
        }
    }
    int activeVoices() const { int c = 0; for (auto& v : voices) c += v.active ? 1 : 0; return c; }
private:
    static constexpr int kTotal = kVoices + kSpare, kChunk = 128;
    std::array<Voice, kTotal> voices;
    Halver hl, hr;
    float bl[2 * kChunk] = {}, br[2 * kChunk] = {};
    int tail = 0;
    bool pedal = false;
    double sr = 44100.0;
    float bend = 0.0f;
    uint64_t counter = 0;
};

} // namespace poly