#pragma once

#include <map>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

namespace polyui
{
constexpr int kW = 900, kH = 600;   // design canvas; the window scales from 75 % to 200 %

// "Seed in a Retort": emerald night, the sample as a seed in a glass flask, branches grow all around it.
class Main : public juce::Component
{
public:
    enum Ctl { cNone = 0, cSampleBox, cGenopatch, cMutate, cMutAmount, cReset, cGate, cGrab, cVolume, cDna };
    explicit Main (PolymerAudioProcessor&);
    ~Main() override;

    void advance (float dt);                 // animation + sync with the processor
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverNode = -2; hoverGene = -1; hoverCtl = cNone; }
    void mouseDoubleClick (const juce::MouseEvent&) override;

    void loadFile (const juce::File&);
    void setDragHover (bool b) { dragHover = b; }
    void setDnaOpen (bool b) { dnaOpen = b; }

private:
    struct Leaf
    {
        int id = 0, parent = 0, gen = 1;
        float angle = 0, length = 0.5f, heat = 0.5f, match = -1.0f;
        bool geno = false;
        float shown = 0.0f;        // displayed length (grows towards `length`)
        float flash = 0.0f, curl = 0.0f;
        juce::Point<float> tip, base;
    };

    void sync();
    void layoutLeaves();
    float branchLen (int gen) const { return 182.0f * std::pow (0.62f, (float) std::max (0, gen - 1)); }
    juce::Point<float> posOf (int id) const;
    int  nodeAt (juce::Point<float>) const;
    int  geneAt (juce::Point<float>) const;
    Ctl  ctlAt (juce::Point<float>) const;
    void browse();
    void showExportMenu();
    void showLeafMenu (int id);
    juce::Colour leafColour (float heat) const;

    void drawBackground (juce::Graphics&);
    void drawLeftPanel (juce::Graphics&);
    void drawPlant (juce::Graphics&);
    void drawSeed (juce::Graphics&);
    void drawDna (juce::Graphics&);
    void drawHeader (juce::Graphics&);

    PolymerAudioProcessor& proc;
    std::vector<Leaf> leaves;
    std::map<int, float> shownLen;           // keeps the growth animation across syncs
    int lastPlantVersion = -1, lastSampleVersion = -1, selectedId = 0, hoverNode = -2, hoverGene = -1;
    Ctl hoverCtl = cNone, pressCtl = cNone;
    uint32_t lastTrigger = 0;
    float time = 0.0f, level = 0.0f, seedFlash = 0.0f, errorTimer = 0.0f;
    bool hasSource = false, dragHover = false, growing = false, dnaOpen = false;
    float dnaAnim = 0.0f;
    float progress = 0.0f;
    std::vector<float> peaks;
    juce::String fileName;
    std::array<float, poly::kNumElements> genes {};

    // dragging
    int dragFrom = -1, dragGene = -1;        // node a new branch grows from / gene being edited
    bool dragging = false;
    float dragAngle = 0.0f, dragLength = 0.0f, dragGeneStart = 0.0f, dragParamStart = 0.0f;
    juce::Point<float> dragPos;

    std::unique_ptr<juce::FileChooser> chooser;
    juce::Random rnd { 7 };
    struct Mote { float x, y, vy, r, a; };
    std::vector<Mote> motes;
};
} // namespace polyui

//==============================================================================
class PolymerEditor : public juce::AudioProcessorEditor,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    explicit PolymerEditor (PolymerAudioProcessor&);
    ~PolymerEditor() override;

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff03100a)); }
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { main.setDragHover (true); }
    void fileDragExit (const juce::StringArray&) override { main.setDragHover (false); }
    void filesDropped (const juce::StringArray&, int, int) override;

    void advanceAnimation (float seconds);   // used by the screenshot test
    void showDna (bool b) { main.setDnaOpen (b); }

private:
    void timerCallback() override;
    PolymerAudioProcessor& proc;
    polyui::Main main;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PolymerEditor)
};
