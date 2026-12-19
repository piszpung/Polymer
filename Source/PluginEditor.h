#pragma once

#include <map>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

namespace polyui
{
constexpr int kW = 900, kH = 600;   // design canvas; the window scales from 75 % to 200 %

// fonts (Inter, embedded) and the dark look of menus
juce::Font font (float size, bool bold = false);
class Look : public juce::LookAndFeel_V4
{
public:
    Look();
    juce::Font getPopupMenuFont() override { return font (13.0f); }
    void drawCornerResizer (juce::Graphics&, int w, int h, bool over, bool dragging) override;
};

// "Orbit": a near-black field, the plant in thin white lines with square leaves, one lime accent,
// every control a word in the bar at the bottom.
class Main : public juce::Component
{
public:
    enum Ctl { cNone = 0, cSampleBox, cGenopatch, cMutate, cMutAmount, cVolume, cGate, cReset, cDna, cScale, cGrab, kNumCtl };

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
    std::function<void (float)> onScale;     // the editor resizes the window

private:
    struct Leaf
    {
        int id = 0, parent = 0, gen = 1;
        float angle = 0, length = 0.5f, heat = 0.5f, match = -1.0f;
        bool geno = false;
        float shown = 0.0f, flash = 0.0f;
        juce::Point<float> tip, base;
    };

    void sync();
    void layoutLeaves();
    void layoutBar();
    float branchLen (int gen) const { return 205.0f * std::pow (0.6f, (float) std::max (0, gen - 1)); }
    juce::Point<float> posOf (int id) const;
    int  nodeAt (juce::Point<float>) const;
    int  geneAt (juce::Point<float>) const;
    Ctl  ctlAt (juce::Point<float>) const;
    void browse();
    void showExportMenu();
    void showLeafMenu (int id);
    void showScaleMenu();

    void drawTop (juce::Graphics&);
    void drawPlant (juce::Graphics&);
    void drawBar (juce::Graphics&);
    void drawDna (juce::Graphics&);

    PolymerAudioProcessor& proc;
    std::vector<Leaf> leaves;
    std::map<int, float> shownLen;
    std::array<juce::Rectangle<float>, kNumCtl> ctlRect {};
    int lastPlantVersion = -1, lastSampleVersion = -1, selectedId = 0, hoverNode = -2, hoverGene = -1;
    Ctl hoverCtl = cNone, pressCtl = cNone;
    uint32_t lastTrigger = 0;
    float time = 0.0f, level = 0.0f, seedFlash = 0.0f, errorTimer = 0.0f;
    bool hasSource = false, dragHover = false, growing = false, dnaOpen = false;
    float progress = 0.0f, dnaAnim = 0.0f;
    std::vector<float> peaks;
    juce::String fileName;
    std::array<float, poly::kNumElements> genes {};

    int dragFrom = -1, dragGene = -1;
    bool dragging = false;
    float dragAngle = 0.0f, dragLength = 0.0f, dragValueStart = 0.0f;
    juce::Point<float> dragPos;

    std::unique_ptr<juce::FileChooser> chooser;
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

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff111214)); }
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { main.setDragHover (true); }
    void fileDragExit (const juce::StringArray&) override { main.setDragHover (false); }
    void filesDropped (const juce::StringArray&, int, int) override;

    void advanceAnimation (float seconds);   // used by the screenshot test
    void showDna (bool b) { main.setDnaOpen (b); }
    void setScale (float s);                 // 0.75 .. 2.0 (also from the SCALE menu)

private:
    void timerCallback() override;
    PolymerAudioProcessor& proc;
    polyui::Look look;
    polyui::Main main;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PolymerEditor)
};
