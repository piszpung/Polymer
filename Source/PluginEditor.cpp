#include "PluginEditor.h"
#include "BinaryData.h"

using namespace polyui;

//==============================================================================
juce::Font polyui::font (float size, bool bold)
{
    static juce::Typeface::Ptr regular = juce::Typeface::createSystemTypefaceFor (BinaryData::InterRegular_ttf, BinaryData::InterRegular_ttfSize);
    static juce::Typeface::Ptr semibold = juce::Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_ttf, BinaryData::InterSemiBold_ttfSize);
    auto tf = bold ? semibold : regular;
    if (tf == nullptr) return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
    return juce::Font (juce::FontOptions().withTypeface (tf).withHeight (size));
}

namespace
{
constexpr float kTau = 6.2831853f;

// palette
const juce::Colour kBg (0xff111214), kInk (0xfff2f2f2), kDim (0xff7c7f86), kAcc (0xff9dff5c);
inline juce::Colour faint (float a) { return juce::Colours::white.withAlpha (a); }

// layout (design pixels)
const juce::Point<float> kC { 450.0f, 300.0f };                    // the seed
constexpr float kTopH = 52.0f, kBarY = 552.0f;
const juce::Rectangle<float> kPlantArea { 0.0f, kTopH, (float) kW, kBarY - kTopH };
const juce::Rectangle<float> kDna { 24.0f, 470.0f, 852.0f, 72.0f };


void drawWord (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> r, juce::Colour c, bool bold = true, float size = 11.0f)
{
    g.setColour (c); g.setFont (font (size, bold).withExtraKerningFactor (0.14f));
    g.drawText (t, r, juce::Justification::centredLeft, false);
}
float wordWidth (const juce::String& t, bool bold = true, float size = 11.0f)
{
    return juce::GlyphArrangement::getStringWidth (font (size, bold).withExtraKerningFactor (0.14f), t);
}

void square (juce::Graphics& g, juce::Point<float> c, float s, juce::Colour col, bool filled = true, float stroke = 1.0f)
{
    const auto r = juce::Rectangle<float> (s, s).withCentre (c);
    g.setColour (col);
    if (filled) g.fillRect (r); else g.drawRect (r, stroke);
}

uint32_t hashId (int id) { uint32_t x = (uint32_t) id * 2654435761u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; return x; }
} // namespace

Look::Look()
{
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff1a1b1e));
    setColour (juce::PopupMenu::textColourId, kInk);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff2a2c30));
    setColour (juce::PopupMenu::highlightedTextColourId, kAcc);
    setColour (juce::PopupMenu::headerTextColourId, kDim);
}

void Look::drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging)
{
    const float s = (float) std::min (w, h);
    g.setColour ((over || dragging) ? kInk : kDim.withAlpha (0.6f));
    for (int i = 1; i <= 2; ++i) { const float k = s * 0.36f * (float) i; g.drawLine ((float) w - k, (float) h - 3.0f, (float) w - 3.0f, (float) h - k, 1.0f); }
}

//==============================================================================
Main::Main (PolymerAudioProcessor& p) : proc (p) { setOpaque (true); layoutBar(); }
Main::~Main() = default;

void Main::sync()
{
    if (proc.getSampleVersion() != lastSampleVersion)
    {
        lastSampleVersion = proc.getSampleVersion();
        peaks = proc.getPeaks();
        hasSource = proc.hasSource();
        shownLen.clear();
    }
    const int pv = proc.getPlantVersion();
    if (pv == lastPlantVersion) return;
    lastPlantVersion = pv;
    const auto nv = proc.getNodes();
    selectedId = proc.getSelected();
    genes = proc.getElements (selectedId);
    leaves.clear();
    for (auto& n : nv)
    {
        Leaf l; l.id = n.id; l.parent = n.parent; l.gen = n.generation; l.angle = n.angle; l.length = n.length;
        l.heat = n.heat; l.match = n.match; l.geno = n.genopatch;
        auto it = shownLen.find (n.id);
        l.shown = it != shownLen.end() ? it->second : 0.0f;
        leaves.push_back (l);
    }
    for (auto it = shownLen.begin(); it != shownLen.end();)
    {
        bool found = false; for (auto& l : leaves) if (l.id == it->first) { found = true; break; }
        it = found ? std::next (it) : shownLen.erase (it);
    }
}

juce::Point<float> Main::posOf (int id) const
{
    if (id <= 0) return kC;
    for (auto& l : leaves) if (l.id == id) return l.tip;
    return kC;
}

void Main::layoutLeaves()
{
    for (auto& l : leaves)
    {
        l.base = posOf (l.parent);
        l.tip = l.base + juce::Point<float> (std::cos (l.angle), std::sin (l.angle)) * (l.shown * branchLen (l.gen));
    }
}

// the words of the bottom bar, left to right (GRAB SAMPLE on the right)
void Main::layoutBar()
{
    const float y = kBarY + 12.0f, h = 24.0f;
    float x = 24.0f;
    auto place = [&] (Ctl c, const juce::String& longest)
    {
        const float w = wordWidth (longest);
        ctlRect[(size_t) c] = { x, y, w, h };
        x += w + 26.0f;
    };
    place (cGenopatch, "DISTILLING 100%");
    place (cMutate, "MUTATE");
    place (cMutAmount, "MUTATION 100%");
    place (cVolume, "VOLUME -24.0 dB");
    place (cGate, "NOTE CUT");
    place (cReset, "RESET");
    place (cDna, "DNA");
    place (cScale, "SCALE 200%");
    const float gw = wordWidth ("GRAB SAMPLE");
    ctlRect[(size_t) cGrab] = { (float) kW - 24.0f - gw, y, gw, h };
    ctlRect[(size_t) cSampleBox] = { (float) kW - 24.0f - 300.0f, 14.0f, 300.0f, 26.0f };
}

void Main::advance (float dt)
{
    time += dt;
    sync();
    growing = proc.isGrowing();
    progress = proc.getGrowProgress();
    for (auto& l : leaves)
    {
        l.shown += (l.length - l.shown) * std::min (1.0f, dt * (growing ? 2.5f : 6.0f));
        shownLen[l.id] = l.shown;
        l.flash = std::max (0.0f, l.flash - dt * 1.8f);
    }
    layoutLeaves();
    if (proc.getTriggerCount() != lastTrigger)
    {
        lastTrigger = proc.getTriggerCount();
        const int id = proc.getLastTriggerId();
        if (id == 0) seedFlash = 1.0f;
        for (auto& l : leaves) if (l.id == id) l.flash = 1.0f;
    }
    seedFlash = std::max (0.0f, seedFlash - dt * 1.8f);
    errorTimer = std::max (0.0f, errorTimer - dt);
    dnaAnim += ((dnaOpen ? 1.0f : 0.0f) - dnaAnim) * std::min (1.0f, dt * 12.0f);
    level += (std::min (1.0f, proc.takeOutputPeak()) - level) * 0.3f;
    repaint();
}

//==============================================================================
void Main::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    drawPlant (g);
    drawTop (g);
    if (dnaAnim > 0.01f) drawDna (g);
    drawBar (g);
}

void Main::drawTop (juce::Graphics& g)
{
    g.setColour (kInk); g.setFont (font (15.0f, true).withExtraKerningFactor (0.32f));
    g.drawText ("POLYMER", juce::Rectangle<float> (24.0f, 14.0f, 200.0f, 26.0f), juce::Justification::centredLeft, false);
    g.setColour (kDim); g.setFont (font (10.0f, true).withExtraKerningFactor (0.24f));
    g.drawText ("ALEMBIC SAMPLER", juce::Rectangle<float> (140.0f, 14.0f, 200.0f, 26.0f), juce::Justification::centredLeft, false);

    // the sample: file name and a hairline waveform, top right (click = browse, drop anywhere)
    const auto box = ctlRect[(size_t) cSampleBox];
    const bool hot = dragHover || hoverCtl == cSampleBox;
    const auto wave = juce::Rectangle<float> (box.getRight() - 110.0f, box.getY() + 4.0f, 110.0f, box.getHeight() - 8.0f);
    if (hasSource && ! peaks.empty())
    {
        juce::Path p;
        const float mid = wave.getCentreY(), hh = wave.getHeight() * 0.5f;
        for (size_t i = 0; i < peaks.size(); i += 2)
        {
            const float x = wave.getX() + wave.getWidth() * (float) i / (float) (peaks.size() - 1), h = std::max (0.5f, std::min (1.0f, peaks[i]) * hh);
            p.addRectangle (x, mid - h, 0.8f, 2.0f * h);
        }
        g.setColour ((seedFlash > 0.05f ? kInk.interpolatedWith (kAcc, seedFlash) : kInk).withAlpha (hot ? 1.0f : 0.75f)); g.fillPath (p);
        g.setColour (hot ? kInk : kDim); g.setFont (font (11.0f));
        g.drawText (fileName.isNotEmpty() ? fileName : juce::String ("sample"), box.withTrimmedRight (wave.getWidth() + 12.0f), juce::Justification::centredRight, true);
    }
    else
    {
        g.setColour (hot ? kAcc : kDim); g.setFont (font (11.0f, true).withExtraKerningFactor (0.14f));
        g.drawText (errorTimer > 0.0f ? "DROP A SAMPLE FIRST" : "DROP A SAMPLE, OR CLICK TO BROWSE", box, juce::Justification::centredRight, false);
    }

    // what is selected, centred under the top line
    juce::String info;
    if (selectedId == 0) info = hasSource ? "SEED  /  ORIGINAL SAMPLE" : "";
    else for (auto& l : leaves) if (l.id == selectedId)
        info = juce::String (l.geno ? "ALEMBIC  /  " : "BRANCH  /  ") + "GEN " + juce::String (l.gen)
               + (l.match >= 0.0f ? "  /  MATCH " + juce::String (juce::roundToInt (l.match)) + "%" : juce::String());
    g.setColour (kDim); g.setFont (font (10.0f, true).withExtraKerningFactor (0.2f));
    g.drawText (info, juce::Rectangle<float> (0.0f, kTopH + 6.0f, (float) kW, 14.0f), juce::Justification::centred, false);

    // hairline under the top bar; while distilling it fills with the progress
    g.setColour (faint (0.08f)); g.fillRect (24.0f, kTopH - 1.0f, (float) kW - 48.0f, 1.0f);
    if (growing) { g.setColour (kAcc); g.fillRect (24.0f, kTopH - 1.0f, ((float) kW - 48.0f) * progress, 1.0f); }
}

void Main::drawPlant (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (kPlantArea.toNearestInt());

    // orbits: how far a first branch reaches
    for (int k = 1; k <= 3; ++k)
    {
        const float r = branchLen (1) * (float) k / 3.0f;
        g.setColour (faint (k == 3 ? 0.07f : 0.045f)); g.drawEllipse (kC.x - r, kC.y - r, 2 * r, 2 * r, 1.0f);
    }
    // degree ticks on the outer orbit
    for (int i = 0; i < 72; ++i)
    {
        const float a = (float) i * kTau / 72.0f, r = branchLen (1), l = (i % 6 == 0) ? 6.0f : 3.0f;
        g.setColour (faint (i % 6 == 0 ? 0.16f : 0.08f));
        g.drawLine (kC.x + std::cos (a) * r, kC.y + std::sin (a) * r, kC.x + std::cos (a) * (r + l), kC.y + std::sin (a) * (r + l), 1.0f);
    }

    // branches: thin straight lines, fainter with every generation
    for (auto& l : leaves)
    {
        g.setColour (faint (std::max (0.3f, 0.85f - 0.15f * (float) (l.gen - 1))));
        g.drawLine ({ l.base, l.tip }, 1.0f);
    }
    // leaves: white squares; the selected one is lime with a frame
    for (auto& l : leaves)
    {
        const bool sel = l.id == selectedId, hov = l.id == hoverNode;
        const float grown = std::min (1.0f, l.shown / std::max (0.05f, l.length));
        const float s = (sel ? 8.0f : l.geno ? 6.0f : 5.0f) * (0.4f + 0.6f * grown) + 3.0f * l.flash;
        auto c = sel ? kAcc : kInk;
        if (l.flash > 0.01f) c = c.interpolatedWith (kAcc, l.flash);
        if (! sel && ! hov) c = c.withAlpha (0.9f);
        square (g, l.tip, s, c);
        if (sel) square (g, l.tip, s + 9.0f, kAcc.withAlpha (0.7f), false);
        else if (hov) square (g, l.tip, s + 7.0f, faint (0.5f), false);
        if (hov)
        {
            const juce::String t = l.match >= 0.0f ? juce::String (juce::roundToInt (l.match)) + "%" : "GEN " + juce::String (l.gen);
            g.setColour (kInk); g.setFont (font (10.0f, true).withExtraKerningFactor (0.1f));
            g.drawText (t, juce::Rectangle<float> (l.tip.x + 10.0f, l.tip.y - 7.0f, 60.0f, 14.0f), juce::Justification::centredLeft, false);
        }
    }

    // the seed: a square frame; lit when the sample is there
    {
        const bool sel = selectedId == 0, hov = hoverNode == 0;
        square (g, kC, 15.0f, hasSource ? kInk : kDim, false, 1.3f);
        if (hasSource) square (g, kC, 5.0f + 4.0f * seedFlash + 2.0f * level, sel ? kAcc : kInk.interpolatedWith (kAcc, seedFlash));
        if (sel && hasSource) square (g, kC, 26.0f, kAcc.withAlpha (0.7f), false);
        else if (hov) square (g, kC, 24.0f, faint (0.4f), false);
    }

    // the branch being dragged out
    if (dragging && dragFrom >= 0)
    {
        const auto a = posOf (dragFrom);
        int gen = 1; for (auto& l : leaves) if (l.id == dragFrom) gen = l.gen + 1;
        const float r = branchLen (gen) * dragLength;
        const auto b = a + juce::Point<float> (std::cos (dragAngle), std::sin (dragAngle)) * r;
        juce::Path ring; ring.addEllipse (a.x - r, a.y - r, 2 * r, 2 * r);
        juce::Path dashed; const float dl[] = { 2.0f, 5.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, ring, dl, 2);
        g.setColour (faint (0.25f)); g.fillPath (dashed);
        juce::Path line; line.startNewSubPath (a); line.lineTo (b);
        juce::Path dline; const float dl2[] = { 4.0f, 3.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dline, line, dl2, 2);
        g.setColour (kAcc); g.fillPath (dline);
        square (g, b, 8.0f, kAcc, false, 1.2f);
        g.setFont (font (10.0f, true));
        g.drawText (juce::String (juce::roundToInt (dragLength * 100.0f)) + "%", juce::Rectangle<float> (b.x + 10.0f, b.y - 7.0f, 50.0f, 14.0f), juce::Justification::centredLeft, false);
    }

    // empty states
    juce::String s;
    if (! hasSource) s = "DROP A SAMPLE ANYWHERE TO PLANT A SEED";
    else if (growing) s = "DISTILLING SOUNDS THAT RESEMBLE YOUR SAMPLE";
    else if (leaves.empty()) s = "PRESS ALEMBIC, OR DRAG FROM THE SEED TO GROW A BRANCH";
    if (s.isNotEmpty() && dnaAnim < 0.5f)
    {
        g.setColour (kDim); g.setFont (font (10.5f, true).withExtraKerningFactor (0.22f));
        g.drawText (s, juce::Rectangle<float> (0.0f, kBarY - 34.0f, (float) kW, 14.0f), juce::Justification::centred, false);
    }
}

void Main::drawBar (juce::Graphics& g)
{
    g.setColour (faint (0.08f)); g.fillRect (24.0f, kBarY, (float) kW - 48.0f, 1.0f);
    auto word = [&] (Ctl c, const juce::String& t, juce::Colour col, bool on = false)
    {
        const auto r = ctlRect[(size_t) c];
        const bool hot = hoverCtl == c;
        drawWord (g, t, r, hot ? (col == kAcc ? kAcc.brighter (0.3f) : kInk) : col);
        if (on || hot) { g.setColour ((on ? kAcc : kInk).withAlpha (on ? 0.9f : 0.5f)); g.fillRect (r.getX(), r.getBottom() - 3.0f, wordWidth (t), 1.0f); }
    };
    auto valueWord = [&] (Ctl c, const juce::String& name, const juce::String& value, float frac)
    {
        const auto r = ctlRect[(size_t) c];
        const bool hot = hoverCtl == c || pressCtl == c;
        const float nw = wordWidth (name + " ");
        drawWord (g, name, r, hot ? kInk : kDim);
        drawWord (g, value, r.withTrimmedLeft (nw), kInk);
        const float tw = wordWidth (name + " " + value);
        g.setColour (faint (0.12f)); g.fillRect (r.getX(), r.getBottom() - 3.0f, tw, 1.0f);
        g.setColour (hot ? kAcc : kInk.withAlpha (0.7f)); g.fillRect (r.getX(), r.getBottom() - 3.0f, tw * std::clamp (frac, 0.0f, 1.0f), 1.0f);
    };

    if (growing) word (cGenopatch, "DISTILLING " + juce::String (juce::roundToInt (progress * 100.0f)) + "%", kAcc, true);
    else word (cGenopatch, "ALEMBIC", kAcc);
    word (cMutate, "MUTATE", kDim);
    const float mut = proc.apvts.getRawParameterValue ("chaos")->load();
    valueWord (cMutAmount, "MUTATION", juce::String (juce::roundToInt (mut)) + "%", mut / 100.0f);
    const float vol = proc.apvts.getRawParameterValue ("volume")->load();
    valueWord (cVolume, "VOLUME", juce::String (vol, 1) + " dB", (vol + 24.0f) / 30.0f);
    const bool gate = proc.apvts.getRawParameterValue ("gate")->load() > 0.5f;
    word (cGate, "NOTE CUT", gate ? kInk : kDim, gate);
    word (cReset, "RESET", kDim);
    word (cDna, "DNA", dnaOpen ? kInk : kDim, dnaOpen);
    const int pct = juce::roundToInt ((float) getTopLevelComponent()->getWidth() / (float) kW * 100.0f);
    word (cScale, "SCALE " + juce::String (pct) + "%", kDim);

    // GRAB SAMPLE with a tiny output meter in front of it
    const auto gr = ctlRect[(size_t) cGrab];
    word (cGrab, "GRAB SAMPLE", hasSource ? kInk : kDim);
    const float lw = 28.0f, lx = gr.getX() - lw - 14.0f, ly = gr.getCentreY() - 0.5f;
    g.setColour (faint (0.12f)); g.fillRect (lx, ly, lw, 1.0f);
    const float db = level > 1.0e-6f ? 20.0f * std::log10 (level) : -100.0f;
    g.setColour (db > -1.0f ? juce::Colour (0xffff6a5c) : kAcc); g.fillRect (lx, ly - 0.5f, lw * std::clamp ((db + 48.0f) / 48.0f, 0.0f, 1.0f), 2.0f);
}

void Main::drawDna (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.setOpacity (dnaAnim);
    g.addTransform (juce::AffineTransform::translation (0.0f, (1.0f - dnaAnim) * 16.0f));
    g.setColour (kBg.withAlpha (0.94f)); g.fillRect (kDna.expanded (24.0f, 8.0f).withBottom (kBarY));
    g.setColour (faint (0.08f)); g.fillRect (kDna.getX(), kDna.getY() - 8.0f, kDna.getWidth(), 1.0f);
    const bool editable = selectedId > 0 && ! growing;
    const float cw = kDna.getWidth() / (float) poly::kNumElements;
    for (int i = 0; i < poly::kNumElements; ++i)
    {
        const auto col = juce::Rectangle<float> (kDna.getX() + cw * (float) i, kDna.getY(), cw, kDna.getHeight()).reduced (10.0f, 6.0f);
        const float v = editable ? genes[(size_t) i] : 0.0f;
        const bool hot = editable && (hoverGene == i || dragGene == i);
        drawWord (g, poly::element (i).name, col.withHeight (16.0f), editable ? (hot ? kInk : kDim) : kDim.withAlpha (0.5f), true, 10.5f);
        if (editable)
        {
            g.setColour (kInk); g.setFont (font (18.0f));
            g.drawText (juce::String (juce::roundToInt (v * 100.0f)), col.withTrimmedTop (18.0f).withHeight (24.0f), juce::Justification::centredLeft, false);
        }
        const float y = col.getBottom() - 6.0f;
        g.setColour (faint (0.12f)); g.fillRect (col.getX(), y, col.getWidth(), 1.0f);
        if (editable)
        {
            g.setColour (hot ? kAcc : kInk); g.fillRect (col.getX(), y, col.getWidth() * v, 1.0f);
            square (g, { col.getX() + col.getWidth() * v, y + 0.5f }, 5.0f, hot ? kAcc : kInk);
        }
    }
    if (! editable)
    {
        g.setColour (kDim); g.setFont (font (10.5f, true).withExtraKerningFactor (0.2f));
        g.drawText (growing ? "DNA OPENS WHEN THE ALEMBIC IS DONE" : "SELECT A LEAF TO SHAPE ITS DNA", kDna.withTrimmedTop (22.0f).withHeight (20.0f), juce::Justification::centred, false);
    }
}

//==============================================================================
int Main::nodeAt (juce::Point<float> p) const
{
    if (! kPlantArea.contains (p) || (dnaOpen && p.y > kDna.getY() - 8.0f)) return -2;
    int best = -2; float bd = 1.0e9f;
    for (auto& l : leaves) { const float d = l.tip.getDistanceFrom (p); if (d < 14.0f && d < bd) { bd = d; best = l.id; } }
    if (best >= 0) return best;
    if (p.getDistanceFrom (kC) < 16.0f) return 0;
    return -2;
}

int Main::geneAt (juce::Point<float> p) const
{
    if (! dnaOpen || ! kDna.contains (p)) return -1;
    return std::clamp ((int) ((p.x - kDna.getX()) / (kDna.getWidth() / (float) poly::kNumElements)), 0, poly::kNumElements - 1);
}

Main::Ctl Main::ctlAt (juce::Point<float> p) const
{
    for (int c = 1; c < kNumCtl; ++c) if (ctlRect[(size_t) c].expanded (6.0f, 4.0f).contains (p)) return (Ctl) c;
    return cNone;
}

void Main::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.position;
    hoverCtl = ctlAt (p);
    hoverNode = hasSource ? nodeAt (p) : -2;
    hoverGene = geneAt (p);
    setMouseCursor (hoverCtl == cMutAmount || hoverCtl == cVolume || (hoverGene >= 0 && selectedId > 0) ? juce::MouseCursor::LeftRightResizeCursor
                    : hoverCtl != cNone || hoverNode >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void Main::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    dragging = false; dragFrom = -1; dragGene = -1;
    pressCtl = ctlAt (p);
    if (e.mods.isPopupMenu())
    {
        if (pressCtl == cGrab) showExportMenu();
        else if (pressCtl == cScale) showScaleMenu();
        else if (pressCtl == cNone) if (const int n = nodeAt (p); n >= 0 && hasSource) showLeafMenu (n);
        pressCtl = cNone; return;
    }
    if (pressCtl == cMutAmount) { dragValueStart = proc.apvts.getParameter ("chaos")->getValue(); return; }
    if (pressCtl == cVolume)    { dragValueStart = proc.apvts.getParameter ("volume")->getValue(); return; }
    if (pressCtl != cNone) return;
    if (const int gi = geneAt (p); gi >= 0)
    {
        if (selectedId > 0 && ! growing) { dragGene = gi; dragValueStart = genes[(size_t) gi]; }
        return;
    }
    if (const int n = nodeAt (p); n >= 0 && hasSource) { dragFrom = n; dragPos = p; }
}

void Main::mouseDrag (const juce::MouseEvent& e)
{
    const auto p = e.position;
    const float dx = (float) e.getDistanceFromDragStartX();
    auto setParam = [&] (const char* id, float frac) { if (auto* prm = proc.apvts.getParameter (id)) prm->setValueNotifyingHost (std::clamp (frac, 0.0f, 1.0f)); };
    const float fine = e.mods.isShiftDown() ? 0.2f : 1.0f;
    if (pressCtl == cMutAmount) { setParam ("chaos", dragValueStart + dx * fine / 200.0f); return; }
    if (pressCtl == cVolume)    { setParam ("volume", dragValueStart + dx * fine / 200.0f); return; }
    if (pressCtl == cGrab && hasSource && e.getDistanceFromDragStart() > 6)
    {
        pressCtl = cNone;
        const auto file = proc.exportSound (selectedId, fileName);
        if (file.existsAsFile())
            juce::DragAndDropContainer::performExternalDragDropOfFiles (juce::StringArray (file.getFullPathName()), false, this);
        return;
    }
    if (dragGene >= 0)
    {
        proc.setElement (selectedId, dragGene, std::clamp (dragValueStart + dx * fine / 160.0f, 0.0f, 1.0f));
        genes = proc.getElements (selectedId);
        return;
    }
    if (dragFrom >= 0 && (dragging || e.getDistanceFromDragStart() > 8))
    {
        dragging = true;
        const auto a = posOf (dragFrom);
        int gen = 1; for (auto& l : leaves) if (l.id == dragFrom) gen = l.gen + 1;
        const auto d = p - a;
        const float na = std::atan2 (d.y, d.x), nl = std::clamp (d.getDistanceFromOrigin() / branchLen (gen), 0.05f, 1.0f);
        const bool moved = std::fabs (na - dragAngle) > 0.02f || std::fabs (nl - dragLength) > 0.015f;
        dragAngle = na; dragLength = nl;
        if (moved && ! growing) proc.previewBranch (dragFrom, dragAngle, dragLength);   // you hear it while you drag
    }
}

void Main::mouseUp (const juce::MouseEvent& e)
{
    const Ctl released = ctlAt (e.position);
    if (pressCtl != cNone && pressCtl == released && e.getDistanceFromDragStart() < 6)
    {
        switch (pressCtl)
        {
            case cSampleBox: browse(); break;
            case cGenopatch: if (! hasSource) errorTimer = 2.5f; else if (! growing) proc.startAlembic(); break;
            case cMutate:    if (! hasSource) errorTimer = 2.5f; else if (! growing) proc.mutate(); break;
            case cReset:     if (! growing) proc.resetPlant(); break;
            case cGate:      if (auto* prm = proc.apvts.getParameter ("gate")) prm->setValueNotifyingHost (prm->getValue() > 0.5f ? 0.0f : 1.0f); break;
            case cGrab:      proc.auditionSelected(); break;
            case cDna:       dnaOpen = ! dnaOpen; break;
            case cScale:     showScaleMenu(); break;
            default: break;
        }
    }
    else if (dragFrom >= 0)
    {
        if (dragging) { if (! growing) proc.growBranch (dragFrom, dragAngle, dragLength); else proc.endPreview(); }
        else proc.select (dragFrom, true);
    }
    dragging = false; dragFrom = -1; dragGene = -1; pressCtl = cNone;
}

void Main::mouseDoubleClick (const juce::MouseEvent& e)
{
    const Ctl c = ctlAt (e.position);
    auto reset = [&] (const char* id) { if (auto* prm = proc.apvts.getParameter (id)) prm->setValueNotifyingHost (prm->getDefaultValue()); };
    if (c == cMutAmount) reset ("chaos");
    if (c == cVolume) reset ("volume");
}

void Main::showScaleMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Interface size");
    const int cur = juce::roundToInt ((float) getTopLevelComponent()->getWidth() / (float) kW * 100.0f);
    const int sizes[] = { 75, 100, 125, 150, 175, 200 };
    for (int s : sizes) m.addItem (s, juce::String (s) + "%", true, std::abs (cur - s) <= 2);
    juce::Component::SafePointer<Main> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options(), [safe] (int r) { if (safe != nullptr && r > 0 && safe->onScale) safe->onScale ((float) r / 100.0f); });
}

void Main::showLeafMenu (int id)
{
    juce::PopupMenu m;
    if (id == 0)
    {
        m.addItem (1, "Play the sample");
        m.addItem (2, "Distill with the Alembic", ! growing);
    }
    else
    {
        m.addItem (1, "Play");
        m.addItem (3, "Distill more from here", ! growing);
        m.addItem (4, "Grow 6 branches (mutate)", ! growing);
        m.addSeparator();
        m.addItem (5, "Keep only this branch", ! growing);
        m.addItem (6, "Delete this branch", ! growing);
    }
    juce::Component::SafePointer<Main> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options(), [safe, id] (int r)
    {
        if (safe == nullptr) return;
        auto& p = safe->proc;
        switch (r)
        {
            case 1: p.select (id, true); break;
            case 2: p.startAlembic (0); break;
            case 3: p.select (id, false); p.startAlembic (id); break;
            case 4: p.select (id, false); p.mutate(); break;
            case 5: p.keepOnly (id); break;
            case 6: p.deleteBranch (id); break;
            default: break;
        }
    });
}

void Main::loadFile (const juce::File& f)
{
    dragHover = false;
    if (proc.loadSampleFile (f)) fileName = f.getFileNameWithoutExtension();
    else errorTimer = 2.5f;
}

void Main::browse()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a sample", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
    juce::Component::SafePointer<Main> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (safe != nullptr && f.existsAsFile()) safe->loadFile (f);
                          });
}

void Main::showExportMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Grab sample saves to:");
    m.addItem (1, proc.getExportDir().getFullPathName(), false);
    m.addSeparator();
    m.addItem (2, "Choose export folder...");
    m.addItem (3, "Open export folder");
    juce::Component::SafePointer<Main> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options(), [safe] (int r)
    {
        if (safe == nullptr) return;
        if (r == 2)
        {
            safe->chooser = std::make_unique<juce::FileChooser> ("Choose the folder for exported samples", safe->proc.getExportDir());
            safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                        [safe] (const juce::FileChooser& fc)
                                        {
                                            const auto d = fc.getResult();
                                            if (safe != nullptr && d.isDirectory()) safe->proc.setExportDir (d);
                                        });
        }
        else if (r == 3) { auto d = safe->proc.getExportDir(); d.createDirectory(); d.revealToUser(); }
    });
}

//==============================================================================
PolymerEditor::PolymerEditor (PolymerAudioProcessor& p) : AudioProcessorEditor (&p), proc (p), main (p)
{
    setOpaque (true);
    setLookAndFeel (&look);
    addAndMakeVisible (main);
    main.onScale = [this] (float s) { setScale (s); };
    // resizable, fixed aspect ratio; the size is saved with the project (read it first: the limits resize the window)
    const int w0 = proc.getUiWidth() > 0 ? juce::jlimit (kW * 3 / 4, kW * 2, proc.getUiWidth()) : kW;
    setResizable (true, true);
    setResizeLimits (kW * 3 / 4, kH * 3 / 4, kW * 2, kH * 2);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) kW / (double) kH);
    setSize (w0, juce::roundToInt ((double) w0 * kH / kW));
    startTimerHz (30);
}

PolymerEditor::~PolymerEditor() { stopTimer(); setLookAndFeel (nullptr); }

void PolymerEditor::setScale (float s)
{
    s = juce::jlimit (0.75f, 2.0f, s);
    setSize (juce::roundToInt ((float) kW * s), juce::roundToInt ((float) kH * s));
}

void PolymerEditor::resized()
{
    main.setTransform (juce::AffineTransform::scale ((float) getWidth() / (float) kW));
    main.setBounds (0, 0, kW, kH);
    proc.setUiWidth (getWidth());
}

void PolymerEditor::timerCallback() { main.advance (1.0f / 30.0f); }
void PolymerEditor::advanceAnimation (float seconds) { for (float t = 0.0f; t < seconds; t += 1.0f / 30.0f) main.advance (1.0f / 30.0f); }

bool PolymerEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
    {
        const auto ext = juce::File (f).getFileExtension().toLowerCase();
        if (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac" || ext == ".mp3" || ext == ".ogg") return true;
    }
    return false;
}

void PolymerEditor::filesDropped (const juce::StringArray& files, int, int)
{
    main.setDragHover (false);
    for (auto& f : files)
        if (isInterestedInFileDrag (juce::StringArray (f))) { main.loadFile (juce::File (f)); return; }
}
