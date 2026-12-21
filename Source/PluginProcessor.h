#pragma once

#include <atomic>
#include <memory>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Sampler.h"
#include "AlembicNet.h"

// What the editor needs to know about one branch of the plant.
struct NodeView
{
    int id = 0;
    int parent = 0;          // 0 = the seed (the sample)
    int generation = 1;
    float angle = 0.0f;      // direction of the branch (radians, 0 = right, clockwise)
    float length = 0.5f;     // 0..1 (how far the sound moved from its parent)
    float heat = 0.5f;       // 0 = cool / soft .. 1 = hot / bright (leaf colour)
    float match = -1.0f;     // % match to the sample for Alembic branches, -1 for mutations
    bool genopatch = false;
};

class PolymerAudioProcessor : public juce::AudioProcessor
{
public:
    static constexpr int kMaxNodes = 120;      // branches kept (the oldest leaves wither)
    static constexpr int kMutateMin = 4, kMutateMax = 6;   // branches a later MUTATE grows from the selected sound
    static constexpr int kFirstMain = 6, kFirstMin = 16, kFirstMax = 24;   // the first MUTATE: 6 sounds like the sample + their variations, 16..24 in all

    PolymerAudioProcessor();
    ~PolymerAudioProcessor() override;

    // ---- juce::AudioProcessor -------------------------------------------------------------------
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Polymer"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- API used by the editor (message thread) -----------------------------------------------------
    bool loadSampleFile (const juce::File&);          // false = could not read / silent
    bool startAlembic (int fromId = 0);                // distils sounds like the sample: 0 = a new plant, else 6 branches from that leaf
    static constexpr double kAlembicSeconds = 12.0;    // search time (a faster computer gets further)
    bool isGrowing() const { return growing.load(); }
    float getGrowProgress() const { return growProgress.load(); }
    int  growBranch (int parentId, float angle, float length);   // Synplant-style: a new branch, returns its id (-1 = none)
    void mutate();                                     // a few branches around the selected one
    void pressMutate();                                // the MUTATE button: an empty plant grows ~20 sounds like the sample, otherwise mutate()
    bool plantIsEmpty() const;
    // live preview while a branch is dragged out: a held note follows the branch's angle and length
    void previewBranch (int parentId, float angle, float length);
    void endPreview();
    void deleteBranch (int id);                        // the branch and everything that grew from it
    void keepOnly (int id);                            // keeps this branch, the way to it and what grew from it
    void select (int id, bool audition);
    void auditionSelected();
    bool hasSource() const;
    int  getSelected() const;
    std::vector<NodeView> getNodes() const;
    std::vector<float> getPeaks() const;               // waveform thumbnail of the sample
    float getSourceSeconds() const;
    void resetPlant();                                 // drops all branches, keeps the sample
    std::array<float, poly::kNumElements> getElements (int id) const;
    void setElement (int id, int element, float value);   // edits the branch's DNA in place
    bool canEdit (int id) const;                       // false for the seed (it is the sample itself)

    juce::File getExportDir() const;                   // where "grab sample" writes its .wav files
    void setExportDir (const juce::File&);
    juce::String getExportDirName() const;
    juce::File exportSound (int id, const juce::String& baseName) const;   // 24-bit WAV; invalid File on failure
    int  getUiWidth() const { return uiWidth.load(); }        // editor size, saved with the project (0 = default)
    void setUiWidth (int w) { uiWidth.store (w); }
    int  getSampleVersion() const { return sampleVersion.load(); }
    int  getPlantVersion() const { return plantVersion.load(); }   // changes whenever branches change
    bool sourceWasTrimmed() const { return trimmed.load(); }
    uint32_t getTriggerCount() const { return triggerCount.load(); }
    float takeOutputPeak() { return outPeak.exchange (0.0f); }
    int  getLastTriggerId() const { return lastTriggerId.load(); }

    juce::AudioProcessorValueTreeState apvts;

    // test hook: blocks until Alembic has finished
    bool waitUntilIdle (int timeoutMs) const;
    bool hasNetwork() const { return net.ready(); }
    int voicesForTest() const { return synth.activeVoices() * 100 + sampler.activeVoices(); }
    void setPatchForTest (int id, const poly::Patch& q) { const juce::ScopedLock sl (lock); if (Node* n = findLocked (id)) { n->patch = q; if (selected == id) applySelectionLocked(); } }
    poly::Patch patchOf (int id) const { const juce::ScopedLock sl (lock); const Node* n = findLocked (id); return n ? n->patch : poly::Patch(); }   // tests

private:
    struct Node
    {
        int id = 0, parent = -1, gen = 0;
        poly::Patch patch;
        float angle = 0.0f, length = 0.5f, match = -1.0f;
        bool geno = false;
    };

    class Worker : public juce::Thread
    {
    public:
        explicit Worker (PolymerAudioProcessor& o) : juce::Thread ("Polymer Alembic"), owner (o) {}
        void run() override { owner.workerLoop (*this); }
    private:
        PolymerAudioProcessor& owner;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void workerLoop (juce::Thread&);
    void runAlembic (juce::Thread&, int epochAtStart, int fromId);
    void growFirst (juce::Thread&, int epochAtStart);
    static float soundDifference (const poly::Patch& parent, const poly::Patch& child);
    void refineSeedBase (juce::Thread&);
    poly::Patch branchPatchLocked (int parentId, float angle, float length) const;
    void setSource (poly::Audio&&, bool wasTrimmed, const juce::MemoryBlock* encoded = nullptr);
    Node* findLocked (int id);
    const Node* findLocked (int id) const;
    void pruneLocked();
    void applySelectionLocked();
    static float heatOf (const poly::Patch&);
    void bump() { plantVersion.fetch_add (1); }

    // the plant (guarded by `lock`; the audio thread never touches it)
    mutable juce::CriticalSection lock;
    std::vector<Node> nodes;                                   // nodes[0] = the seed (the sample)
    std::shared_ptr<poly::Sound> source;                      // the sample itself
    std::vector<std::pair<std::shared_ptr<poly::Sound>, juce::uint32>> oldSources;   // kept alive a few seconds: voices fade out
    int selected = 0, nextId = 1, epoch = 0;
    float refRms = 0.0f, holdSeconds = 1.0f, rootGuess = 0.0f;
    bool previewActive = false;
    juce::String exportDirPath;
    juce::MemoryBlock sourceFlac;
    std::vector<float> sourcePeaks;

    Worker worker { *this };
    std::atomic<bool> growRequest { false }, growing { false }, seedRequest { false };
    poly::Patch seedBase;                                      // guarded by lock: what branches from the seed start from
    int growFrom = 0;                                          // guarded by lock
    std::atomic<float> growProgress { 0.0f };

    // audio thread side
    std::atomic<const poly::Sound*> activeSample { nullptr };  // non-null = the seed is selected: keys play the sample
    poly::SharedPatch activePatch;                             // otherwise keys play this patch
    std::atomic<int> auditionReq { 0 };                        // 1 = play the sample, 2 = play the patch
    std::atomic<int> previewCmd { 0 }, previewVersion { 0 };   // 1 = start a held preview note, 3 = stop it
    int previewSeen = 0;
    bool previewOn = false;
    std::atomic<int> sampleVersion { 0 }, plantVersion { 0 }, lastTriggerId { 0 }, selectedForAudio { 0 };
    std::atomic<uint32_t> triggerCount { 0 };
    std::atomic<bool> trimmed { false }, hasAudioSource { false };
    std::atomic<int> uiWidth { 0 };
    std::atomic<float> outPeak { 0.0f }, holdSecondsForAudio { 1.0f };
    poly::Sampler sampler;
    poly::SynthEngine synth;
    int auditionVoiceLeft = 0, auditionVoice = -1;
    uint64_t auditionAge = 0;
    double hostRate = 44100.0;
    float lastVol = -1.0f;                                     // the volume glides over a block (no zipper noise); < 0 = jump
    std::atomic<float>* pMutation = nullptr;
    std::atomic<float>* pVolume = nullptr;
    juce::AudioFormatManager formats;
    poly::net::Mlp net;                                        // the Alembic's trained first guess (read-only after construction)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PolymerAudioProcessor)
};
