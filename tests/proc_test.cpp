// Headless test of PolymerAudioProcessor (Genopatch version).  usage: proc_test sample.wav
#include "../Source/PluginProcessor.h"
#include <cstdio>
#include <set>
#include <string>

static int failures = 0;
static void check (const char* name, bool ok, const std::string& extra = "")
{
    std::printf ("%s  %s  %s\n", ok ? "PASS" : "FAIL", name, extra.c_str());
    if (! ok) ++failures;
}

// plays `blocks` of 512 samples; note on at the start (if note >= 0), note off after `offAfter` blocks; returns energy
static double play (PolymerAudioProcessor& p, int blocks, int note, int offAfter, bool& finite, float* peak = nullptr, double* zeroRate = nullptr, double* tailEnergy = nullptr)
{
    double e = 0.0, tail = 0.0; finite = true; float pk = 0.0f; long zc = 0, cnt = 0; float prev = 0.0f;
    for (int b = 0; b < blocks; ++b)
    {
        juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer m;
        if (b == 0 && note >= 0) m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
        if (b == offAfter && note >= 0) m.addEvent (juce::MidiMessage::noteOff (1, note), 0);
        p.processBlock (buf, m);
        for (int i = 0; i < 512; ++i)
        {
            const float v = buf.getSample (0, i);
            if (! std::isfinite (v)) finite = false;
            e += (double) v * v; pk = std::max (pk, std::fabs (v));
            if (offAfter >= 0 && b > offAfter + 440) tail += (double) v * v;   // after the longest release (4 s)
            if (b < 20) { if ((prev < 0.0f) != (v < 0.0f)) ++zc; prev = v; ++cnt; }
        }
    }
    if (peak) *peak = pk;
    if (zeroRate) *zeroRate = cnt ? (double) zc / (double) cnt : 0.0;
    if (tailEnergy) *tailEnergy = tail;
    return e;
}

// lets an audition (the plugin plays a new sound by itself) ring out before measuring
static void settle (PolymerAudioProcessor& p)
{
    juce::AudioBuffer<float> b (2, 512);
    for (int k = 0; k < 450; ++k) { juce::MidiBuffer m; b.clear(); p.processBlock (b, m); }
}

int main (int argc, char** argv)
{
    if (argc < 2) return 2;
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File sample (argv[1]);
    bool fin = true;

    PolymerAudioProcessor proc;
    proc.setPlayConfigDetails (0, 2, 48000.0, 512);
    proc.prepareToPlay (48000.0, 512);

    check ("the Alembic's network is built in", proc.hasNetwork());
    check ("starts empty", ! proc.hasSource() && proc.getNodes().empty());
    check ("no sound without a sample", play (proc, 10, 60, -1, fin) == 0.0);
    check ("Alembic without a sample is refused", ! proc.startAlembic());
    check ("missing file is rejected", ! proc.loadSampleFile (juce::File ("/nonexistent/file.wav")));
    check ("load sample", proc.loadSampleFile (sample));
    check ("seed selected, no branches yet", proc.hasSource() && proc.getNodes().empty() && proc.getSelected() == 0);
    { const double e = play (proc, 60, -1, -1, fin); check ("loading auditions the sample", e > 1e-3 && fin, "energy " + std::to_string (e)); }
    { float pk; const double e = play (proc, 60, 60, -1, fin, &pk); check ("MIDI plays the sample while the seed is selected", e > 1e-3 && fin && pk <= 1.0f); }

    // ---- Genopatch ----
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    check ("the plant is empty: MUTATE will grow it", proc.plantIsEmpty());
    proc.pressMutate();
    check ("the first MUTATE grows the plant", proc.isGrowing());
    check ("a second start while growing is refused", ! proc.startAlembic());
    for (int k = 0; k < 1000 && proc.getNodes().empty(); ++k) juce::Thread::sleep (10);      // until the first sound is ready
    const auto mid = proc.getNodes();
    check ("sounds appear one by one while it grows", proc.isGrowing() && mid.size() > 0 && mid.size() < 16 && proc.getGrowProgress() > 0.0f && proc.getGrowProgress() < 1.0f,
           std::to_string (mid.size()) + " sounds, progress " + std::to_string (proc.getGrowProgress()));
    if (! mid.empty())
    {   // a ready sound can be played while the rest grows, and it never changes afterwards
        const auto early = proc.patchOf (mid[0].id);
        float pk; const double e = (proc.select (mid[0].id, false), play (proc, 40, 60, 20, fin, &pk));
        check ("a ready sound plays while the plant still grows", e > 1e-4 && pk <= 1.0f);
        proc.waitUntilIdle (120000);
        const auto late = proc.patchOf (mid[0].id);
        float dd = 0; for (int i = 0; i < poly::kGenes; ++i) dd += std::fabs (early.g[(size_t) i] - late.g[(size_t) i]);
        check ("a ready sound stays the same", dd < 1e-6f && proc.getSelected() == mid[0].id, "change " + std::to_string (dd));
        proc.select (0, false);
        proc.resetPlant();
        check ("after RESET the plant is empty again", proc.plantIsEmpty());
        proc.pressMutate();
        check ("after RESET, MUTATE grows the plant again", proc.isGrowing());
    }
    check ("Alembic finishes", proc.waitUntilIdle (120000));
    const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
    auto nodes = proc.getNodes();
    bool allSeed = true; float bestMatch = 0, worstMatch = 100;
    int mains = 0, vars = 0; float varBest = 0;
    for (auto& n : nodes)
    {
        if (n.generation == 1) { ++mains; allSeed &= n.parent == 0 && n.genopatch; bestMatch = std::max (bestMatch, n.match); worstMatch = std::min (worstMatch, n.match); }
        else { ++vars; bool okp = false; for (auto& q : nodes) okp |= q.id == n.parent && q.generation == 1; allSeed &= okp && n.generation == 2; varBest = std::max (varBest, n.match); }
    }
    check ("the first MUTATE grows 16-24 sounds: 6 like the sample + their variations", mains == 6 && vars >= 10 && vars <= 18 && allSeed,
           std::to_string (mains) + " + " + std::to_string (vars));
    check ("the variations still resemble the sample", varBest > 25.0f, "best variation " + std::to_string (varBest) + " %");
    check ("they resemble the sample", bestMatch > 35.0f, "best " + std::to_string (bestMatch) + " %, worst " + std::to_string (worstMatch) + " %, " + std::to_string (secs) + " s");
    {
        int sel = proc.getSelected(); float selMatch = -1;
        for (auto& n : nodes) if (n.id == sel) selMatch = n.match;
        nodes.erase (std::remove_if (nodes.begin(), nodes.end(), [] (const NodeView& n) { return n.generation != 1; }), nodes.end());
        check ("the best match is selected at the end", sel > 0 && std::fabs (selMatch - bestMatch) < 0.01f);
    }
    {
        float pk;
        const double e = play (proc, 80, 60, 40, fin, &pk);
        check ("MIDI plays the selected patch (a synth now)", e > 1e-3 && fin && pk <= 1.0f, "peak " + std::to_string (pk));
        // pitch of note 60 and 72 (YIN on 0.4 s of output); the synth plays chromatically
        auto f0Of = [&] (int note)
        {
            poly::Audio a; a.sr = 48000.0; a.resize (512 * 40);
            for (int bl = 0; bl < 40; ++bl)
            {
                juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer m;
                if (bl == 0) m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
                proc.processBlock (buf, m);
                for (int i = 0; i < 512; ++i) { a.ch[0][(size_t) (bl * 512 + i)] = buf.getSample (0, i); a.ch[1][(size_t) (bl * 512 + i)] = buf.getSample (1, i); }
            }
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::allNotesOff (1), 0); juce::AudioBuffer<float> b2 (2, 512); proc.processBlock (b2, off);
            for (int k = 0; k < 200; ++k) { juce::MidiBuffer m; b2.clear(); proc.processBlock (b2, m); }
            return poly::detail::detectF0 (a);
        };
        // (a plain sound at the same root: the distilled one may have a sub oscillator an octave down, which the pitch detector follows)
        const int sel = proc.getSelected(); const auto kept = proc.patchOf (sel);
        poly::Patch plain; plain.g[poly::gSub] = 0.0f; plain.g[poly::gSustain] = 1.0f; plain.root = kept.root; proc.setPatchForTest (sel, plain);
        settle (proc);
        const float f60 = f0Of (60), f72 = f0Of (72);
        proc.setPatchForTest (sel, kept);
        check ("one octave up plays an octave higher", f60 > 0.0f && std::fabs (f72 / f60 - 2.0f) < 0.12f, std::to_string (f60) + " Hz -> " + std::to_string (f72) + " Hz");
    }
    {   // note-off releases the voice
        double tailRel;
        play (proc, 520, 60, 20, fin, nullptr, nullptr, &tailRel);
        check ("note-off releases the synth voice", tailRel < 1e-5, std::to_string (tailRel));
    }

    // ---- Synplant-style branches ----
    const int from = nodes[0].id;
    const int a = proc.growBranch (from, 0.7f, 0.5f);
    const auto ea = proc.getElements (a);
    {
        auto nv = proc.getNodes(); bool ok = false;
        for (auto& n : nv) if (n.id == a) ok = n.parent == from && n.generation == 2 && n.length >= 0.25f && n.length <= 1.0f && std::fabs (n.angle - 0.7f) < 1e-4f;
        check ("growBranch makes a child with the dragged angle and length", a > 0 && ok && proc.getSelected() == a);
    }
    const int b = proc.growBranch (from, 0.7f, 0.5f);
    const int c = proc.growBranch (from, 0.75f, 0.5f);
    const int d = proc.growBranch (from, 0.7f + 3.14159f, 0.5f);
    const int e1 = proc.growBranch (from, 0.7f, 0.08f);
    auto diff = [&] (int x, int y) { const auto p = proc.getElements (x), q = proc.getElements (y); float s = 0; for (int i = 0; i < poly::kNumElements; ++i) s += std::fabs (p[(size_t) i] - q[(size_t) i]); return s; };
    check ("same angle + length = the same sound", diff (a, b) < 1e-5f);
    check ("a nearby angle = a similar sound, the opposite angle = a different one", diff (a, c) < diff (a, d) * 0.5f,
           std::to_string (diff (a, c)) + " vs " + std::to_string (diff (a, d)));
    check ("a short branch stays close to its parent", diff (e1, from) < diff (a, from), std::to_string (diff (e1, from)) + " vs " + std::to_string (diff (a, from)));
    (void) ea;
    {
        const size_t before = proc.getNodes().size();
        proc.select (a, false);
        proc.mutate();
        int kids = 0; for (auto& n : proc.getNodes()) kids += n.parent == a ? 1 : 0;
        const int added = (int) (proc.getNodes().size() - before);
        check ("a later MUTATE grows 4-6 branches from the selected one", kids >= PolymerAudioProcessor::kMutateMin && kids <= PolymerAudioProcessor::kMutateMax && added == kids,
               std::to_string (kids));
        proc.pressMutate();
        int kids2 = 0; for (auto& n : proc.getNodes()) kids2 += n.parent == proc.getSelected() ? 1 : 0;
        check ("the MUTATE button on a grown plant mutates (no new plant)", ! proc.isGrowing() && ! proc.plantIsEmpty());
    }
    {   // live preview while dragging: the held note follows the branch, nothing is added until release
        const size_t before = proc.getNodes().size();
        const int sel = proc.getSelected();
        proc.previewBranch (sel, 1.0f, 0.3f);
        bool f2; const double e1 = play (proc, 20, -1, -1, f2);
        proc.previewBranch (sel, 2.5f, 0.9f);
        const double e2 = play (proc, 20, -1, -1, f2);
        check ("preview plays while dragging and adds no branch", e1 > 1e-4 && e2 > 1e-4 && f2 && proc.getNodes().size() == before && proc.getSelected() == sel);
        proc.endPreview();
        const double e3 = play (proc, 200, -1, -1, f2);
        const double e4 = play (proc, 20, -1, -1, f2);
        check ("ending the preview stops the note", e4 < 1e-6, std::to_string (e3) + " then " + std::to_string (e4));
        const int nb = proc.growBranch (sel, 2.5f, 0.9f);
        const double e5 = play (proc, 20, -1, -1, f2);
        check ("releasing grows the branch and plays it", nb > 0 && proc.getNodes().size() == before + 1 && e5 > 1e-4);
    }
    {   // DNA editing
        const int s = proc.getSelected();
        proc.setElement (s, 0, 0.9f);
        const float v = proc.getElements (s)[0];
        proc.setElement (s, 0, 0.1f);
        const float w = proc.getElements (s)[0];
        check ("FIRE gene follows the slider", v > 0.75f && w < 0.25f, std::to_string (v) + " / " + std::to_string (w));
        check ("the seed's DNA cannot be edited", ! proc.canEdit (0) && proc.canEdit (s));
        float pk; const double en = play (proc, 40, 60, 20, fin, &pk);
        check ("an edited patch still plays", en > 1e-4 && fin && pk <= 1.0f);
    }

    // ---- leaf menu ----
    {
        // delete removes the branch and what grew from it
        const int root = proc.growBranch (0, 0.3f, 0.6f);
        const int kid = proc.growBranch (root, 0.4f, 0.5f);
        const int kid2 = proc.growBranch (kid, 0.4f, 0.5f);
        const size_t before = proc.getNodes().size();
        proc.deleteBranch (kid);
        bool gone = true; for (auto& n : proc.getNodes()) gone &= n.id != kid && n.id != kid2;
        check ("delete removes the branch and its children", gone && proc.getNodes().size() == before - 2);
        // keep only: the way to it and what grew from it
        const int k1 = proc.growBranch (root, 1.0f, 0.5f);
        const int k2 = proc.growBranch (k1, 1.0f, 0.5f);
        proc.keepOnly (k1);
        std::set<int> ids; for (auto& n : proc.getNodes()) ids.insert (n.id);
        check ("keep only keeps the path and the sub-branches", ids == std::set<int> { root, k1, k2 } && proc.getSelected() == k1, std::to_string (ids.size()) + " left");
        // distill more from here: 6 Alembic branches as children of that leaf, the rest stays
        check ("distill from a leaf accepted", proc.startAlembic (k2));
        check ("distill from a leaf finishes", proc.waitUntilIdle (120000));
        int kids = 0; float bm = 0; for (auto& n : proc.getNodes()) if (n.parent == k2 && n.genopatch) { ++kids; bm = std::max (bm, n.match); }
        check ("6 distilled branches grow from that leaf, the rest stays", kids == 6 && proc.getNodes().size() == 9, "best " + std::to_string (bm) + " %");
    }

    // ---- export ----
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("polymer_test_exports");
        dir.deleteRecursively(); proc.setExportDir (dir);
        const int ex = proc.getSelected();
        const auto f0 = proc.exportSound (0, "test"), f1 = proc.exportSound (ex, "test"), f2 = proc.exportSound (ex, "test");
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r0 (fm.createReaderFor (f0)), r1 (fm.createReaderFor (f1));
        check ("export the sample as a 24-bit wav", r0 != nullptr && r0->numChannels == 2 && r0->bitsPerSample == 24 && r0->lengthInSamples > 1000, f0.getFileName().toStdString());
        check ("export a branch as a wav (rendered synth)", r1 != nullptr && r1->lengthInSamples > 2000 && f1 != f0, f1.getFileName().toStdString());
        check ("exporting again never overwrites", f2.existsAsFile() && f2 != f1 && f1.existsAsFile());
        check ("export of an unknown id fails cleanly", ! proc.exportSound (99999, "x").existsAsFile());
    }

    // ---- limit ----
    {
        juce::Random r (3);
        for (int i = 0; i < 70; ++i) { const auto nv = proc.getNodes(); proc.growBranch (nv[(size_t) r.nextInt ((int) nv.size())].id, r.nextFloat() * 6.28f, r.nextFloat()); }
        check ("the plant never exceeds the limit", (int) proc.getNodes().size() <= PolymerAudioProcessor::kMaxNodes, std::to_string (proc.getNodes().size()));
        std::set<int> ids; bool parentsOk = true;
        for (auto& n : proc.getNodes()) ids.insert (n.id);
        for (auto& n : proc.getNodes()) parentsOk &= n.parent == 0 || ids.count (n.parent) == 1;
        check ("after pruning every branch still has its parent", parentsOk);
    }

    // ---- state ----
    {
        proc.apvts.getParameter ("chaos")->setValueNotifyingHost (0.7f);
        juce::MemoryBlock st; proc.getStateInformation (st);
        PolymerAudioProcessor p2; p2.setPlayConfigDetails (0, 2, 48000.0, 512); p2.prepareToPlay (48000.0, 512);
        p2.setStateInformation (st.getData(), (int) st.getSize());
        const auto n1 = proc.getNodes(), n2 = p2.getNodes();
        bool same = n1.size() == n2.size();
        for (size_t i = 0; same && i < n1.size(); ++i)
            same = n1[i].id == n2[i].id && n1[i].parent == n2[i].parent && std::fabs (n1[i].angle - n2[i].angle) < 1e-4f && std::fabs (n1[i].length - n2[i].length) < 1e-4f
                   && std::fabs (n1[i].heat - n2[i].heat) < 1e-3f && n1[i].genopatch == n2[i].genopatch;
        float dna = 0; for (auto& n : n1) { const auto p = proc.getElements (n.id), q = p2.getElements (n.id); for (int i = 0; i < 6; ++i) dna += std::fabs (p[(size_t) i] - q[(size_t) i]); }
        check ("restored project: same plant", p2.hasSource() && same, std::to_string (n1.size()) + " / " + std::to_string (n2.size()));
        check ("restored project: same DNA", dna < 1e-2f, std::to_string (dna));
        check ("restored selection and parameters", p2.getSelected() == proc.getSelected() && std::fabs (p2.apvts.getRawParameterValue ("chaos")->load() - 70.0f) < 0.2f);
        float pk; const double en = play (p2, 40, 60, 20, fin, &pk);
        check ("restored project plays", en > 1e-4 && fin);

        // an old (version 5) project: only the sample comes back
        juce::XmlElement old ("PolymerState");
        auto* cloud = old.createNewChildElement ("Cloud");
        juce::MemoryBlock flac;
        { auto x = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize()); flac.fromBase64Encoding (x->getChildByName ("Plant")->getStringAttribute ("flac")); }
        cloud->setAttribute ("flac", flac.toBase64Encoding());
        auto* nd = cloud->createNewChildElement ("Node"); nd->setAttribute ("id", 1); nd->setAttribute ("parent", 0); nd->setAttribute ("seed", "1234"); nd->setAttribute ("chaos", 0.4);
        juce::MemoryBlock ob; juce::AudioProcessor::copyXmlToBinary (old, ob);
        PolymerAudioProcessor p3; p3.setStateInformation (ob.getData(), (int) ob.getSize());
        check ("an old Polymer project opens with its sample", p3.hasSource() && p3.getNodes().empty());
        // a v6 project: 26 genes per branch -> loads, the new genes stay off
        {
            auto x = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize());
            for (auto* b : x->getChildByName ("Plant")->getChildWithTagNameIterator ("Branch"))
            {
                juce::StringArray g; g.addTokens (b->getStringAttribute ("genes"), ",", ""); g.removeRange (poly::kGenesV6, 100);
                b->setAttribute ("genes", g.joinIntoString (","));
            }
            juce::MemoryBlock vb; juce::AudioProcessor::copyXmlToBinary (*x, vb);
            PolymerAudioProcessor p5; p5.setPlayConfigDetails (0, 2, 48000.0, 512); p5.prepareToPlay (48000.0, 512);
            p5.setStateInformation (vb.getData(), (int) vb.getSize());
            float pk2; bool f3; const double en2 = play (p5, 40, 60, 20, f3, &pk2);
            check ("a v6 project (fewer genes) opens with all its branches and plays", p5.getNodes().size() == proc.getNodes().size() && en2 > 1e-4 && f3);
        }
        {   // a v11 project does not know about engines: its sounds stay on the old one, new sounds keep theirs
            auto x = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize());
            for (auto* b : x->getChildByName ("Plant")->getChildWithTagNameIterator ("Branch")) b->removeAttribute ("engine");
            juce::MemoryBlock vb; juce::AudioProcessor::copyXmlToBinary (*x, vb);
            PolymerAudioProcessor p6; p6.setPlayConfigDetails (0, 2, 48000.0, 512); p6.prepareToPlay (48000.0, 512);
            p6.setStateInformation (vb.getData(), (int) vb.getSize());
            const int id = p6.getSelected();
            check ("a v11 project plays on the engine it was made with", id > 0 && p6.patchOf (id).rev == 1 && p2.patchOf (id).rev == poly::kVoiceRev);
            // sustain pedal: the key is let go but the note is held until the pedal comes up
            poly::Patch q; q.g[poly::gSustain] = 1.0f; q.g[poly::gRelease] = 0.1f; q.g[poly::gString] = 0.0f; p2.setPatchForTest (id, q);
            settle (p2);
            auto run = [&] (juce::MidiMessage msg, int blocks) { double e = 0; for (int k = 0; k < blocks; ++k) { juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; if (k == 0) m.addEvent (msg, 0); p2.processBlock (b, m); if (k > blocks - 20) e += b.getRMSLevel (0, 0, 512); } return e; };
            run (juce::MidiMessage::controllerEvent (1, 64, 127), 1); run (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 20);
            const double held = run (juce::MidiMessage::noteOff (1, 60), 300), gone = run (juce::MidiMessage::controllerEvent (1, 64, 0), 300);
            check ("the sustain pedal holds a note and lets it go", held > 1e-2 && gone < 1e-4, std::to_string (held) + " then " + std::to_string (gone));
        }        const char junk[] = "garbage"; PolymerAudioProcessor p4; p4.setStateInformation (junk, sizeof junk);
        check ("garbage state is ignored", ! p4.hasSource());
    }

    // ---- reset / new sample ----
    {
        const int v = proc.getSampleVersion();
        proc.resetPlant();
        check ("reset removes all branches, keeps the sample", proc.getNodes().empty() && proc.hasSource() && proc.getSelected() == 0 && proc.getSampleVersion() == v);
        proc.growBranch (0, 1.0f, 0.4f);
        check ("branches grow from the seed without the Alembic", proc.getNodes().size() == 1);
        check ("loading a new sample clears the plant", proc.loadSampleFile (sample) && proc.getNodes().empty() && proc.getSampleVersion() == v + 1);
        check ("Alembic can be stopped by a new sample", proc.startAlembic() && proc.loadSampleFile (sample) && proc.waitUntilIdle (10000) && proc.getNodes().empty());
    }

    // ---- stress ----
    {
        proc.growBranch (0, 2.0f, 0.6f);
        bool ok = true; juce::Random r (9);
        for (int b = 0; b < 600; ++b)
        {
            juce::AudioBuffer<float> buf (2, 1 + r.nextInt (1024)); juce::MidiBuffer m;
            for (int k = 0; k < 3; ++k) m.addEvent (juce::MidiMessage::noteOn (1, 20 + r.nextInt (100), (juce::uint8) (1 + r.nextInt (126))), r.nextInt (buf.getNumSamples()));
            if (r.nextInt (4) == 0) m.addEvent (juce::MidiMessage::allNotesOff (1), 0);
            if (r.nextInt (8) == 0) m.addEvent (juce::MidiMessage::pitchWheel (1, r.nextInt (16384)), 0);
            proc.processBlock (buf, m);
            for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < buf.getNumSamples(); ++i) { const float v = buf.getSample (ch, i); if (! std::isfinite (v) || std::fabs (v) > 1.0f) ok = false; }
        }
        check ("MIDI stress: finite and within +-1", ok);
    }
    std::printf (failures ? "%d TEST(S) FAILED\n" : "ALL TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
