// Renders the Polymer window to PNGs (headless).  usage: render_editor <sample.wav> <outdir>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <cstdio>

static void shot (juce::AudioProcessorEditor& ed, const juce::File& f)
{
    juce::Image img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 1.0f);
    f.deleteFile();
    juce::FileOutputStream out (f);
    juce::PNGImageFormat png;
    png.writeImageToStream (img, out);
    std::printf ("wrote %s (%d x %d)\n", f.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
}

static void run (PolymerEditor& ed, PolymerAudioProcessor& p, float seconds)
{
    for (float t = 0.0f; t < seconds; t += 1.0f / 30.0f)
    {
        juce::AudioBuffer<float> blk (2, 512); juce::MidiBuffer mid;
        for (int k = 0; k < 3; ++k) { blk.clear(); p.processBlock (blk, mid); mid.clear(); }
        ed.advanceAnimation (1.0f / 30.0f);
    }
}

int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    juce::ScopedJuceInitialiser_GUI init;
    PolymerAudioProcessor proc;
    proc.setPlayConfigDetails (0, 2, 48000.0, 512);
    proc.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> base (proc.createEditor());
    auto& ed = *dynamic_cast<PolymerEditor*> (base.get());
    const juce::File dir (argv[2]);

    run (ed, proc, 0.5f);
    shot (ed, dir.getChildFile ("1_empty.png"));
    proc.loadSampleFile (juce::File (argv[1]));
    run (ed, proc, 1.0f);
    shot (ed, dir.getChildFile ("2_seed.png"));
    proc.pressMutate();
    for (int i = 0; i < 400 && proc.getGrowProgress() < 0.3f; ++i) { juce::Thread::sleep (40); run (ed, proc, 0.04f); }
    shot (ed, dir.getChildFile ("3_growing.png"));
    for (int i = 0; i < 400 && proc.getGrowProgress() < 0.65f; ++i) { juce::Thread::sleep (40); run (ed, proc, 0.04f); }
    run (ed, proc, 0.3f);
    shot (ed, dir.getChildFile ("3b_growing.png"));
    proc.waitUntilIdle (120000);
    run (ed, proc, 2.0f);
    shot (ed, dir.getChildFile ("4_genopatch_done.png"));
    const auto n = proc.getNodes();
    proc.select (n[2].id, true);
    proc.mutate();
    run (ed, proc, 0.6f);
    const auto n2 = proc.getNodes();
    proc.growBranch (n2.back().id, 0.4f, 0.8f);
    proc.growBranch (n[4].id, -2.4f, 0.6f);
    run (ed, proc, 2.0f);
    shot (ed, dir.getChildFile ("5_plant.png"));
    for (int k = 0; k < 5; ++k) { const auto nn = proc.getNodes(); proc.select (nn.back().id, false); proc.mutate(); run (ed, proc, 0.4f); }
    run (ed, proc, 3.0f);
    shot (ed, dir.getChildFile ("7_zoomed_out.png"));
    ed.showDna (true);
    run (ed, proc, 0.8f);
    shot (ed, dir.getChildFile ("5b_dna.png"));
    ed.showDna (false);
    ed.setScale (1.5f);
    run (ed, proc, 0.3f);
    shot (ed, dir.getChildFile ("6_resized_150.png"));
    std::printf ("%s  scale 150%% is saved in the project (%d px)\n", proc.getUiWidth() == 1350 ? "PASS" : "FAIL", proc.getUiWidth());
    juce::MemoryBlock st; proc.getStateInformation (st);
    PolymerAudioProcessor p2; p2.setStateInformation (st.getData(), (int) st.getSize());
    std::unique_ptr<juce::AudioProcessorEditor> e2 (p2.createEditor());
    std::printf ("%s  a reopened project opens at the saved size (%d x %d)\n", e2->getWidth() == 1350 ? "PASS" : "FAIL", e2->getWidth(), e2->getHeight());
    return 0;
}
