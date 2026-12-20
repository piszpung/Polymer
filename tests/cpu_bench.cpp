// CPU use of Polymer: audio (synth voices), the window (one frame), idle.  usage: cpu_bench sample.wav
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <chrono>
#include <cstdio>

using clk = std::chrono::steady_clock;
static double secs (clk::time_point a) { return std::chrono::duration<double> (clk::now() - a).count(); }

// % of one CPU core needed to play `voices` held notes in real time
static double synthLoad (const poly::Patch& p, int voices, double sr = 48000.0)
{
    poly::SynthEngine e; e.prepare (sr);
    for (int v = 0; v < voices; ++v) e.noteOn (p, 48 + v * 3, 0.8f);
    std::vector<float> L (256), R (256);
    const int blocks = (int) (sr * 4.0 / 256);   // 4 s of audio
    const auto t0 = clk::now();
    for (int b = 0; b < blocks; ++b) { std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f); e.render (L.data(), R.data(), 256); }
    return secs (t0) / 4.0 * 100.0;
}

int main (int argc, char** argv)
{
    if (argc < 2) return 2;
    juce::ScopedJuceInitialiser_GUI init;
    using namespace poly;
    Patch light; light.g[gOsc1Shape] = 0.67f; light.g[gSustain] = 1.0f;
    Patch heavy = light;
    heavy.g[gOscMix] = 0.6f; heavy.g[gFmIndex] = 0.5f; heavy.g[gNoise] = 0.5f; heavy.g[gNoiseDecay] = 0.5f; heavy.g[gSub] = 0.5f;
    heavy.g[gLfoDepth] = 0.5f; heavy.g[gDrive] = 0.6f; heavy.g[gString] = 0.7f; heavy.g[gHpCut] = 0.3f;
    heavy.g[gOsc3Level] = 0.7f; heavy.g[gFormant] = 0.8f; heavy.g[gFiltMode] = 0.3f;

    std::printf ("AUDIO (48 kHz, %% of one CPU core in real time)\n");
    for (int v : { 1, 4, 12 })
        std::printf ("  %2d notes   light patch %5.2f %%   heavy patch (string, vowel, 3 osc, FM...) %5.2f %%\n", v, synthLoad (light, v), synthLoad (heavy, v));

    PolymerAudioProcessor proc; proc.setPlayConfigDetails (0, 2, 48000.0, 256); proc.prepareToPlay (48000.0, 256);
    {   // idle: nothing playing
        juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m;
        const auto t0 = clk::now(); const int blocks = (int) (48000.0 * 4.0 / 256);
        for (int i = 0; i < blocks; ++i) proc.processBlock (b, m);
        std::printf ("  silence (no notes)      %5.3f %%\n", secs (t0) / 4.0 * 100.0);
    }

    proc.loadSampleFile (juce::File (argv[1]));
    proc.pressMutate(); proc.waitUntilIdle (120000);
    for (int i = 0; i < 4; ++i) { const auto n = proc.getNodes(); proc.select (n[(size_t) i].id, false); proc.mutate(); }
    std::printf ("WINDOW (one frame drawn in software, the plant has %d branches; the window redraws 30x per second)\n", (int) proc.getNodes().size());
    std::unique_ptr<juce::AudioProcessorEditor> base (proc.createEditor());
    auto& ed = *dynamic_cast<PolymerEditor*> (base.get());
    for (float s : { 1.0f, 2.0f })
    {
        ed.setScale (s);
        ed.advanceAnimation (1.0f);
        juce::Image img (juce::Image::ARGB, ed.getWidth(), ed.getHeight(), true);
        const int frames = 60;
        const auto t0 = clk::now();
        for (int f = 0; f < frames; ++f) { juce::Graphics g (img); ed.paintEntireComponent (g, true); ed.advanceAnimation (1.0f / 30.0f); }
        const double ms = secs (t0) / frames * 1000.0;
        std::printf ("  %3d %%: %5.2f ms per frame  ->  about %4.1f %% of one core at 30 frames/s\n", (int) (s * 100), ms, ms * 30.0 / 10.0);
    }
    return 0;
}
