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

// "Botanical": cream paper, the plant drawn in dark green ink with irregular, thorny branches,
// every sound a small circle (red when selected), every control a small word in the bar at the bottom.
class Main : public juce::Component
{
public:
    enum Ctl { cNone = 0, cSampleBox, cMutate, cMutAmount, cVolume, cReset, cDna, cScale, cGrab, kNumCtl };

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
    struct Thorn { int i; juce::Point<float> a, b; };
    struct Leaf
    {
        int id = 0, parent = 0, gen = 1;
        float angle = 0, length = 0.5f, heat = 0.5f, match = -1.0f;
        bool geno = false;
        float grow = 0.0f, ready = -1.0f, flash = 0.0f;    // grow 0..1 along the branch; ready = seconds since it became playable
        juce::Point<float> tip, base;
        std::vector<juce::Point<float>> pts;              // the irregular line from base to tip
        std::vector<Thorn> thorns;
        juce::Point<float> pathBase, pathTip;
        float startDist = 0.0f, pathLen = 0.0f;          // ink distance from the seed to where it starts, and its own length
    };
    struct Anim { float age = 0, dur = 1; std::array<float, 9> cum {}; };   // how a branch grows: unsteady speed

    float growOf (const Anim&) const;
    float zoom = 1.0f;                                    // the plant zooms out to stay in the window
    juce::Point<float> toScreen (juce::Point<float> p) const;
    juce::Point<float> toWorld (juce::Point<float> p) const;
    static float inkWidth (float distFromSeed);
    void buildPath (Leaf&) const;
    void sync();
    void layoutLeaves();
    void layoutBar();
    float branchLen (int gen) const { return gen <= 1 ? 172.0f : 140.0f * std::pow (0.93f, (float) (gen - 2)); }   // later generations hardly shrink
    float dotR (int gen) const { return gen <= 1 ? 7.5f : gen == 2 ? 6.0f : 5.0f; }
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
    std::map<int, Anim> anims;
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

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xfff1ebdf)); }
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
