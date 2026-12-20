// Two Polymers in one project: both distil at the same time, then mutate; neither may disturb the other.
#include "../Source/PluginProcessor.h"
#include <cstdio>
static double play (PolymerAudioProcessor& p)
{
    double e = 0; bool fin = true;
    for (int b = 0; b < 60; ++b)
    {
        juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer m;
        if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        p.processBlock (buf, m);
        for (int i = 0; i < 512; ++i) { const float v = buf.getSample (0, i); fin &= std::isfinite (v); e += (double) v * v; }
    }
    return fin ? e : -1;
}
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    PolymerAudioProcessor a, b;
    for (auto* p : { &a, &b }) { p->setPlayConfigDetails (0, 2, 48000.0, 512); p->prepareToPlay (48000.0, 512); p->loadSampleFile (juce::File (argv[1])); }
    a.startAlembic(); b.startAlembic();                        // at the same time
    a.waitUntilIdle (180000); b.waitUntilIdle (180000);
    auto best = [] (PolymerAudioProcessor& p) { float m = 0; for (auto& n : p.getNodes()) m = std::max (m, n.match); return m; };
    std::printf ("both distilled at once: instance 1 best %.0f %%, instance 2 best %.0f %%\n", best (a), best (b));
    // then mutate the selected leaf in both, and play
    a.mutate(); b.mutate();
    std::printf ("after MUTATE: instance 1 %d branches, instance 2 %d branches; both play: %s\n", (int) a.getNodes().size(), (int) b.getNodes().size(),
                 play (a) > 1e-4 && play (b) > 1e-4 ? "yes" : "NO");
    // the second instance without the Alembic: MUTATE straight from the seed
    PolymerAudioProcessor c; c.setPlayConfigDetails (0, 2, 48000.0, 512); c.prepareToPlay (48000.0, 512); c.loadSampleFile (juce::File (argv[1]));
    juce::Thread::sleep (2500);                                // the quick guess of the sample is ready
    c.mutate();
    // how close are those branches to the sample? (a fresh evaluator on the sample)
    poly::Audio au; { juce::AudioFormatManager fm; fm.registerBasicFormats(); std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (juce::File (argv[1])));
        juce::AudioBuffer<float> buf (2, (int) r->lengthInSamples); r->read (&buf, 0, (int) r->lengthInSamples, 0, true, true);
        au.sr = r->sampleRate; au.resize (buf.getNumSamples()); for (int ch = 0; ch < 2; ++ch) std::copy (buf.getReadPointer (ch), buf.getReadPointer (ch) + buf.getNumSamples(), au.ch[(size_t) ch].begin()); }
    const poly::Target tg = poly::makeTarget (au); poly::Evaluator ev (tg);
    poly::Patch saw; saw.root = tg.root; const float dSaw = ev.distance (saw);
    std::printf ("MUTATE without ALEMBIC first: %d branches; a plain saw would match %.0f %%\n", (int) c.getNodes().size(), poly::Evaluator::matchPercent (dSaw));
    float mNew = 0, mOld = 0; int cnt = 0;
    for (auto& n : c.getNodes()) { poly::Patch q = c.patchOf (n.id); mNew += poly::Evaluator::matchPercent (ev.distance (q)); ++cnt; }
    for (int k = 0; k < cnt; ++k) { poly::Patch q = poly::mutate (saw, 17u, (float) k, 0.5f); mOld += poly::Evaluator::matchPercent (ev.distance (q)); }
    std::printf ("  mutations from the seed now match the sample %.0f %% on average; before the fix (mutations of a plain saw) %.0f %%\n", mNew / cnt, mOld / cnt);
    return 0;
}
