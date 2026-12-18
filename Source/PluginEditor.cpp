#include "PluginEditor.h"

using namespace polyui;

namespace
{
juce::Font font (float size, bool bold = false) { return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain)); }
constexpr float kTau = 6.2831853f;

// palette
const juce::Colour kBg (0xff03100a), kInk (0xffbfffd6), kDim (0xff5f9a76), kLine (0xff1a3a28);
const juce::Colour kEmerald (0xff39ff7a), kLime (0xffb4ff3a), kRed (0xffff3a6a), kGlass (0xff7dffa8);

// layout (design pixels)
const juce::Point<float> kC { 556.0f, 300.0f };                   // the seed
const juce::Rectangle<float> kPlantArea { 222.0f, 52.0f, 668.0f, 540.0f };
const juce::Rectangle<float> kSampleBox { 22.0f, 66.0f, 190.0f, 104.0f };
const juce::Rectangle<float> kGenoBtn { 22.0f, 182.0f, 190.0f, 42.0f };
const juce::Rectangle<float> kInfo { 22.0f, 232.0f, 190.0f, 50.0f };
const juce::Rectangle<float> kMutBtn { 22.0f, 292.0f, 190.0f, 34.0f };
const juce::Rectangle<float> kMutAmt { 22.0f, 334.0f, 190.0f, 22.0f };
const juce::Rectangle<float> kResetBtn { 22.0f, 372.0f, 92.0f, 24.0f };
const juce::Rectangle<float> kGateBtn { 120.0f, 372.0f, 92.0f, 24.0f };
const juce::Rectangle<float> kVolume { 22.0f, 412.0f, 190.0f, 22.0f };
const juce::Rectangle<float> kGrab { 746.0f, 16.0f, 132.0f, 28.0f };
const juce::Rectangle<float> kDna { 236.0f, 470.0f, 640.0f, 112.0f };
const juce::Rectangle<float> kDnaBtn { 22.0f, 446.0f, 190.0f, 30.0f };

juce::Colour elementColour (int i)
{
    static const juce::uint32 c[6] = { 0xffff6a3a, 0xff3ac8ff, 0xffd8f4ff, 0xffd0a85a, 0xfff4f0dc, 0xffb0c4ff };
    return juce::Colour (c[std::clamp (i, 0, 5)]);
}

// the alchemical sign of each element, drawn in a box
void drawElementSign (juce::Graphics& g, int i, juce::Rectangle<float> r, juce::Colour c)
{
    const float cx = r.getCentreX(), cy = r.getCentreY(), s = r.getHeight() * 0.5f;
    juce::Path p;
    auto tri = [&] (bool up) { const float d = up ? -1.0f : 1.0f; p.addTriangle (cx, cy + d * s, cx - s * 0.95f, cy - d * s * 0.7f, cx + s * 0.95f, cy - d * s * 0.7f); };
    switch (i)
    {
        case 0: tri (true); break;                                                                    // fire
        case 1: tri (false); break;                                                                   // water
        case 2: tri (true); p.startNewSubPath (cx - s * 0.75f, cy + s * 0.05f); p.lineTo (cx + s * 0.75f, cy + s * 0.05f); break;   // air
        case 3: tri (false); p.startNewSubPath (cx - s * 0.75f, cy - s * 0.05f); p.lineTo (cx + s * 0.75f, cy - s * 0.05f); break;  // earth
        case 4: p.addEllipse (cx - s * 0.8f, cy - s * 0.8f, s * 1.6f, s * 1.6f); p.startNewSubPath (cx - s * 0.8f, cy); p.lineTo (cx + s * 0.8f, cy); break; // salt
        default:                                                                                      // mercury
            p.addEllipse (cx - s * 0.45f, cy - s * 0.55f, s * 0.9f, s * 0.9f);
            p.addCentredArc (cx, cy - s * 0.85f, s * 0.5f, s * 0.35f, 0.0f, kTau * 0.25f, kTau * 0.75f, true);
            p.startNewSubPath (cx, cy + s * 0.35f); p.lineTo (cx, cy + s);
            p.startNewSubPath (cx - s * 0.3f, cy + s * 0.7f); p.lineTo (cx + s * 0.3f, cy + s * 0.7f);
            break;
    }
    g.setColour (c); g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void glow (juce::Graphics& g, juce::Point<float> p, float r, juce::Colour c, float a)
{
    const float R = r * 3.0f;
    juce::ColourGradient gr (c.withAlpha (std::min (1.0f, 0.32f * a)), p.x, p.y, c.withAlpha (0.0f), p.x + R, p.y, true);
    gr.addColour (0.35, c.withAlpha (std::min (1.0f, 0.12f * a)));
    g.setGradientFill (gr); g.fillEllipse (p.x - R, p.y - R, 2.0f * R, 2.0f * R);
}

void pill (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, bool filled, bool hot, float fill = -1.0f)
{
    const float rad = r.getHeight() * 0.5f;
    if (filled)
    {
        glow (g, r.getCentre(), r.getHeight() * 0.45f, kEmerald, hot ? 0.9f : 0.5f);
        g.setColour (kEmerald.withAlpha (hot ? 1.0f : 0.9f)); g.fillRoundedRectangle (r, rad);
        g.setColour (kBg); g.setFont (font (13.0f, true).withExtraKerningFactor (0.18f));
        g.drawText (text, r, juce::Justification::centred, false);
        return;
    }
    if (fill >= 0.0f)   // progress
    {
        g.setColour (kEmerald.withAlpha (0.12f)); g.fillRoundedRectangle (r, rad);
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (r.withWidth (r.getWidth() * std::clamp (fill, 0.0f, 1.0f)).toNearestInt());
        g.setColour (kEmerald.withAlpha (0.55f)); g.fillRoundedRectangle (r, rad);
    }
    g.setColour ((hot ? kInk : kEmerald).withAlpha (hot ? 0.9f : 0.6f)); g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.2f);
    g.setColour (kInk.withAlpha (hot ? 1.0f : 0.85f)); g.setFont (font (11.5f, true).withExtraKerningFactor (0.16f));
    g.drawText (text, r, juce::Justification::centred, false);
}

uint32_t hashId (int id) { uint32_t x = (uint32_t) id * 2654435761u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; return x; }
} // namespace

//==============================================================================
Main::Main (PolymerAudioProcessor& p) : proc (p)
{
    setOpaque (true);
    for (int i = 0; i < 40; ++i) motes.push_back ({ rnd.nextFloat() * kW, rnd.nextFloat() * kH, 4.0f + rnd.nextFloat() * 10.0f, 0.6f + rnd.nextFloat() * 1.2f, 0.1f + rnd.nextFloat() * 0.35f });
}
Main::~Main() = default;

juce::Colour Main::leafColour (float heat) const
{
    heat = std::clamp (0.5f + 1.7f * (heat - 0.5f), 0.0f, 1.0f);   // spread the colours a little more
    return heat < 0.5f ? kEmerald.interpolatedWith (kLime, heat * 2.0f) : kLime.interpolatedWith (kRed, (heat - 0.5f) * 2.0f);
}

void Main::sync()
{
    const int pv = proc.getPlantVersion();
    if (proc.getSampleVersion() != lastSampleVersion)
    {
        lastSampleVersion = proc.getSampleVersion();
        peaks = proc.getPeaks();
        hasSource = proc.hasSource();
        shownLen.clear();
    }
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
        l.curl = ((float) (hashId (n.id) & 1023) / 1023.0f - 0.5f) * 0.9f;
        leaves.push_back (l);
    }
    // forget animation state of branches that are gone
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
    for (auto& l : leaves)   // creation order: parents come first
    {
        l.base = posOf (l.parent);
        const float len = l.shown * branchLen (l.gen);
        l.tip = l.base + juce::Point<float> (std::cos (l.angle), std::sin (l.angle)) * len;
    }
}

void Main::advance (float dt)
{
    time += dt;
    sync();
    growing = proc.isGrowing();
    progress = proc.getGrowProgress();
    for (auto& l : leaves)
    {
        l.shown += (l.length - l.shown) * std::min (1.0f, dt * (growing ? 2.5f : 5.0f));
        shownLen[l.id] = l.shown;
        l.flash = std::max (0.0f, l.flash - dt * 1.6f);
    }
    layoutLeaves();
    if (proc.getTriggerCount() != lastTrigger)
    {
        lastTrigger = proc.getTriggerCount();
        const int id = proc.getLastTriggerId();
        if (id == 0) seedFlash = 1.0f;
        for (auto& l : leaves) if (l.id == id) l.flash = 1.0f;
    }
    seedFlash = std::max (0.0f, seedFlash - dt * 1.6f);
    dnaAnim += ((dnaOpen ? 1.0f : 0.0f) - dnaAnim) * std::min (1.0f, dt * 10.0f);
    errorTimer = std::max (0.0f, errorTimer - dt);
    level += (std::min (1.0f, proc.takeOutputPeak()) - level) * 0.25f;
    for (auto& m : motes) { m.y -= m.vy * dt; if (m.y < 40.0f) { m.y = (float) kH - 120.0f; m.x = rnd.nextFloat() * kW; } }
    repaint();
}

//==============================================================================
void Main::paint (juce::Graphics& g)
{
    drawBackground (g);
    drawHeader (g);
    drawPlant (g);
    drawSeed (g);
    drawLeftPanel (g);
    if (dnaAnim > 0.01f) drawDna (g);
}

void Main::drawBackground (juce::Graphics& g)
{
    g.fillAll (kBg);
    const float pulse = 0.85f + 0.15f * std::sin (time * 0.9f) + 0.4f * level;
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0f3f25).withMultipliedBrightness (pulse), kC.x, kC.y,
                                             kBg.withAlpha (0.0f), kC.x + 340.0f, kC.y, true));
    g.fillRect (getLocalBounds());
    for (auto& m : motes) { g.setColour (kEmerald.withAlpha (m.a * 0.6f)); g.fillEllipse (m.x, m.y, m.r, m.r); }
}

void Main::drawHeader (juce::Graphics& g)
{
    g.setColour (kInk); g.setFont (font (20.0f, true).withExtraKerningFactor (0.42f));
    g.drawText ("POLYMER", juce::Rectangle<float> (22.0f, 14.0f, 220.0f, 30.0f), juce::Justification::centredLeft, false);
    g.setColour (kDim); g.setFont (font (10.0f, true).withExtraKerningFactor (0.3f));
    g.drawText ("ALEMBIC SAMPLER", juce::Rectangle<float> (196.0f, 22.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    pill (g, kGrab, "GRAB SAMPLE", false, hoverCtl == cGrab && hasSource);
}

void Main::drawLeftPanel (juce::Graphics& g)
{
    // sample box
    const bool hot = dragHover || hoverCtl == cSampleBox;
    g.setColour (juce::Colour (0xff06180f)); g.fillRoundedRectangle (kSampleBox, 10.0f);
    g.setColour ((hot ? kEmerald : kLine.brighter (0.4f)).withAlpha (hot ? 0.9f : 1.0f)); g.drawRoundedRectangle (kSampleBox.reduced (0.5f), 10.0f, hot ? 1.6f : 1.0f);
    g.setColour (kDim); g.setFont (font (9.5f, true).withExtraKerningFactor (0.3f));
    g.drawText ("SAMPLE", kSampleBox.reduced (12.0f, 8.0f).withHeight (12.0f), juce::Justification::centredLeft, false);
    const auto wave = kSampleBox.reduced (12.0f, 26.0f).translated (0.0f, 4.0f);
    if (hasSource && ! peaks.empty())
    {
        juce::Path p;
        const float mid = wave.getCentreY(), hh = wave.getHeight() * 0.5f;
        for (size_t i = 0; i < peaks.size(); ++i)
        {
            const float x = wave.getX() + wave.getWidth() * (float) i / (float) (peaks.size() - 1);
            const float h = std::max (0.6f, std::min (1.0f, peaks[i]) * hh);
            p.addRectangle (x, mid - h, std::max (0.8f, wave.getWidth() / (float) peaks.size() - 0.3f), 2.0f * h);
        }
        g.setColour (kEmerald.withAlpha (0.25f + 0.6f * seedFlash)); g.fillPath (p);
        g.setColour (kEmerald.withAlpha (0.9f)); g.fillRect (wave.getX(), mid - 0.5f, wave.getWidth(), 1.0f);
        g.setColour (kInk.withAlpha (0.8f)); g.setFont (font (10.5f));
        g.drawText (fileName.isNotEmpty() ? fileName : juce::String ("sample"), kSampleBox.reduced (12.0f, 8.0f).removeFromBottom (13.0f), juce::Justification::centredLeft, true);
    }
    else
    {
        g.setColour (kInk.withAlpha (0.75f)); g.setFont (font (12.0f, true));
        g.drawText ("Drop a sample here", wave, juce::Justification::centred, false);
        g.setColour (kDim); g.setFont (font (10.0f));
        g.drawText ("or click to browse", wave.translated (0.0f, 16.0f), juce::Justification::centred, false);
    }

    // Genopatch
    if (growing) pill (g, kGenoBtn, "DISTILLING  " + juce::String (juce::roundToInt (progress * 100.0f)) + " %", false, false, progress);
    else pill (g, kGenoBtn, "ALEMBIC", true, hoverCtl == cGenopatch);

    // what is selected
    g.setColour (kInk); g.setFont (font (12.0f, true).withExtraKerningFactor (0.1f));
    juce::String a, b;
    if (errorTimer > 0.0f) { a = "No sample yet"; b = "Drop one into the box above."; }
    else if (selectedId == 0) { a = hasSource ? "SEED" : "EMPTY FLASK"; b = hasSource ? "The original sample" : "Load a sample to begin"; }
    else
    {
        for (auto& l : leaves) if (l.id == selectedId)
        {
            a = (l.geno ? "ALEMBIC BRANCH" : "BRANCH ") + (l.geno ? juce::String() : juce::String (l.id));
            b = "Generation " + juce::String (l.gen) + (l.match >= 0.0f ? "   Match " + juce::String (juce::roundToInt (l.match)) + " %" : juce::String());
        }
    }
    g.drawText (a, kInfo.withHeight (18.0f), juce::Justification::centredLeft, false);
    g.setColour (kDim); g.setFont (font (11.0f));
    g.drawText (b, kInfo.withTrimmedTop (18.0f).withHeight (16.0f), juce::Justification::centredLeft, false);

    // mutate + amount
    pill (g, kMutBtn, "MUTATE", false, hoverCtl == cMutate);
    auto bar = [&] (juce::Rectangle<float> r, const juce::String& name, const juce::String& value, float frac, bool h)
    {
        g.setColour (kDim); g.setFont (font (9.5f, true).withExtraKerningFactor (0.25f));
        g.drawText (name, r.withHeight (11.0f), juce::Justification::centredLeft, false);
        g.setColour (kInk.withAlpha (h ? 1.0f : 0.8f)); g.drawText (value, r.withHeight (11.0f), juce::Justification::centredRight, false);
        const auto t = juce::Rectangle<float> (r.getX(), r.getBottom() - 5.0f, r.getWidth(), 3.0f);
        g.setColour (kLine.brighter (0.3f)); g.fillRoundedRectangle (t, 1.5f);
        g.setColour (kEmerald); g.fillRoundedRectangle (t.withWidth (t.getWidth() * std::clamp (frac, 0.0f, 1.0f)), 1.5f);
        g.fillEllipse (t.getX() + t.getWidth() * std::clamp (frac, 0.0f, 1.0f) - 4.5f, t.getCentreY() - 4.5f, 9.0f, 9.0f);
    };
    const float mut = proc.apvts.getRawParameterValue ("chaos")->load();
    bar (kMutAmt, "MUTATION", juce::String (juce::roundToInt (mut)) + " %", mut / 100.0f, hoverCtl == cMutAmount);
    const float vol = proc.apvts.getRawParameterValue ("volume")->load();
    bar (kVolume, "VOLUME", juce::String (vol, 1) + " dB", (vol + 24.0f) / 30.0f, hoverCtl == cVolume);

    pill (g, kResetBtn, "RESET", false, hoverCtl == cReset);
    const bool gate = proc.apvts.getRawParameterValue ("gate")->load() > 0.5f;
    if (gate) { g.setColour (kEmerald.withAlpha (0.2f)); g.fillRoundedRectangle (kGateBtn, kGateBtn.getHeight() * 0.5f); }
    pill (g, kGateBtn, "NOTE CUT", false, hoverCtl == cGate || gate);

    // hint
    g.setColour (kDim.withAlpha (0.9f)); g.setFont (font (10.0f));
    g.drawFittedText ("Drag from a leaf to grow a branch: its direction picks the change, its length how far it goes. Right-click a leaf for more.",
                      juce::Rectangle<int> (22, 492, 190, 60), juce::Justification::topLeft, 4);
    if (dnaOpen) { g.setColour (kEmerald.withAlpha (0.2f)); g.fillRoundedRectangle (kDnaBtn, kDnaBtn.getHeight() * 0.5f); }
    pill (g, kDnaBtn, dnaOpen ? "HIDE DNA" : "DNA", false, hoverCtl == cDna || dnaOpen);
}

void Main::drawPlant (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (kPlantArea.toNearestInt());

    // guide rings: how far a branch can reach
    for (int k = 1; k <= 3; ++k)
    {
        const float r = branchLen (1) * (float) k / 3.0f;
        juce::Path ring; ring.addEllipse (kC.x - r, kC.y - r, 2 * r, 2 * r);
        juce::Path dashed; const float dl[] = { 1.5f, 6.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, ring, dl, 2);
        g.setColour (kEmerald.withAlpha (0.16f)); g.fillPath (dashed);
    }

    auto stem = [&] (juce::Point<float> a, juce::Point<float> b, float curl, float w, juce::Colour c)
    {
        const auto d = b - a;
        const juce::Point<float> nrm (-d.y, d.x);
        const auto ctl = a + d * 0.5f + nrm * curl * 0.35f;
        juce::Path p; p.startNewSubPath (a); p.quadraticTo (ctl, b);
        g.setColour (c.withAlpha (0.18f)); g.strokePath (p, juce::PathStrokeType (w * 3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (c); g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };

    // stems first, then leaves on top
    for (auto& l : leaves)
        stem (l.base, l.tip, l.curl, std::max (1.0f, 2.2f - 0.4f * (float) (l.gen - 1)), kGlass.withAlpha (0.85f));

    for (auto& l : leaves)
    {
        const bool sel = l.id == selectedId, hov = l.id == hoverNode;
        const auto c = leafColour (l.heat);
        const float sz = (8.0f - 1.2f * (float) std::min (3, l.gen - 1)) * (0.4f + 0.6f * std::min (1.0f, l.shown / std::max (0.05f, l.length)));
        glow (g, l.tip, sz * 1.3f, c, 1.5f + 1.5f * l.flash + (sel ? 1.0f : 0.0f));
        // a leaf pointing along the branch
        const float dx = std::cos (l.angle), dy = std::sin (l.angle);
        const auto ctr = l.tip + juce::Point<float> (dx, dy) * sz * 0.9f;
        juce::Path leaf; leaf.addEllipse (-sz * 1.35f, -sz * 0.6f, sz * 2.7f, sz * 1.2f);
        leaf.applyTransform (juce::AffineTransform::rotation (l.angle).translated (ctr));
        g.setColour (c.interpolatedWith (juce::Colours::white, 0.35f * l.flash)); g.fillPath (leaf);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.drawLine (l.tip.x, l.tip.y, ctr.x + dx * sz * 1.1f, ctr.y + dy * sz * 1.1f, 0.8f);
        if (sel || hov)
        {
            g.setColour (juce::Colours::white.withAlpha (sel ? 0.95f : 0.5f));
            g.drawEllipse (ctr.x - sz * 1.9f, ctr.y - sz * 1.9f, sz * 3.8f, sz * 3.8f, sel ? 1.4f : 1.0f);
        }
        if (hov && l.match >= 0.0f)
        {
            g.setColour (kInk); g.setFont (font (10.5f, true));
            g.drawText (juce::String (juce::roundToInt (l.match)) + " %", juce::Rectangle<float> (ctr.x - 30.0f, ctr.y - sz * 2.0f - 16.0f, 60.0f, 13.0f), juce::Justification::centred, false);
        }
    }

    // the branch being dragged out
    if (dragging && dragFrom >= 0)
    {
        const auto a = posOf (dragFrom);
        int gen = 1; for (auto& l : leaves) if (l.id == dragFrom) gen = l.gen + 1;
        const float r = branchLen (gen) * dragLength;
        const auto b = a + juce::Point<float> (std::cos (dragAngle), std::sin (dragAngle)) * r;
        juce::Path ring; ring.addEllipse (a.x - r, a.y - r, 2 * r, 2 * r);
        juce::Path dashed; const float dl[] = { 3.0f, 5.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, ring, dl, 2);
        g.setColour (kInk.withAlpha (0.35f)); g.fillPath (dashed);
        stem (a, b, 0.0f, 1.6f, kInk.withAlpha (0.8f));
        glow (g, b, 6.0f, kInk, 1.0f);
        g.setColour (kInk); g.fillEllipse (b.x - 4.0f, b.y - 4.0f, 8.0f, 8.0f);
        g.setFont (font (11.0f, true));
        g.drawText (juce::String (juce::roundToInt (dragLength * 100.0f)) + " %", juce::Rectangle<float> (b.x - 30.0f, b.y - 24.0f, 60.0f, 13.0f), juce::Justification::centred, false);
    }

    // status line
    g.setColour (kDim); g.setFont (font (11.0f, true).withExtraKerningFactor (0.12f));
    juce::String s;
    if (! hasSource) s = "DROP A SAMPLE TO PLANT A SEED";
    else if (growing) s = "THE ALEMBIC IS DISTILLING SOUNDS THAT RESEMBLE YOUR SAMPLE";
    else if (leaves.empty()) s = "PRESS ALEMBIC, OR DRAG FROM THE SEED TO GROW A BRANCH";
    if (dnaAnim < 0.5f) g.drawText (s, juce::Rectangle<float> (kPlantArea.getX(), kPlantArea.getBottom() - 28.0f, kPlantArea.getWidth(), 14.0f), juce::Justification::centred, false);
}

void Main::drawSeed (juce::Graphics& g)
{
    // a round-bottom flask seen from the front; the liquid glows with the sample
    const float r = 20.0f;
    const bool sel = selectedId == 0, hov = hoverNode == 0;
    glow (g, kC, r, kEmerald, (hasSource ? 0.9f : 0.3f) + seedFlash * 1.2f + (sel ? 0.4f : 0.0f));
    juce::Path flask;
    flask.addEllipse (kC.x - r, kC.y - r, 2 * r, 2 * r);
    juce::Path neck; neck.addRoundedRectangle (kC.x - 6.0f, kC.y - r - 16.0f, 12.0f, 20.0f, 3.0f);
    g.setColour (juce::Colour (0xff0b2a18)); g.fillPath (flask); g.fillPath (neck);
    if (hasSource)
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (flask);
        const float lv = kC.y - r * (0.1f + 0.05f * std::sin (time * 2.0f));
        juce::Path liquid;
        liquid.startNewSubPath (kC.x - r, lv);
        for (int i = 0; i <= 16; ++i) { const float x = kC.x - r + 2.0f * r * (float) i / 16.0f; liquid.lineTo (x, lv + 2.0f * std::sin (time * 3.0f + (float) i * 0.7f)); }
        liquid.lineTo (kC.x + r, kC.y + r); liquid.lineTo (kC.x - r, kC.y + r); liquid.closeSubPath();
        g.setColour (kEmerald.interpolatedWith (juce::Colours::white, 0.3f * seedFlash)); g.fillPath (liquid);
        for (int i = 0; i < 4; ++i)
        {
            const float ph = std::fmod (time * 0.6f + (float) i * 0.27f, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.5f * (1.0f - ph)));
            g.fillEllipse (kC.x - 8.0f + (float) (i * 5), kC.y + r * 0.8f - ph * r * 1.2f, 3.0f, 3.0f);
        }
    }
    g.setColour (kGlass.withAlpha (sel || hov ? 1.0f : 0.8f));
    g.strokePath (flask, juce::PathStrokeType (1.6f)); g.strokePath (neck, juce::PathStrokeType (1.4f));
    g.setColour (juce::Colours::white.withAlpha (0.55f)); g.fillEllipse (kC.x - r * 0.55f, kC.y - r * 0.6f, 5.0f, 5.0f);
    if (sel) { g.setColour (juce::Colours::white.withAlpha (0.8f)); g.drawEllipse (kC.x - r - 6.0f, kC.y - r - 6.0f, 2 * r + 12.0f, 2 * r + 12.0f, 1.2f); }
}

void Main::drawDna (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.setOpacity (dnaAnim);
    g.addTransform (juce::AffineTransform::translation (0.0f, (1.0f - dnaAnim) * 24.0f));
    g.setColour (juce::Colour (0xf206180f)); g.fillRoundedRectangle (kDna, 12.0f);
    g.setColour (kLine.brighter (0.2f)); g.drawRoundedRectangle (kDna.reduced (0.5f), 12.0f, 1.0f);
    const bool editable = selectedId > 0 && ! growing;
    const float cw = kDna.getWidth() / (float) poly::kNumElements;
    for (int i = 0; i < poly::kNumElements; ++i)
    {
        const auto col = juce::Rectangle<float> (kDna.getX() + cw * (float) i, kDna.getY(), cw, kDna.getHeight());
        if (i > 0) { g.setColour (kLine); g.fillRect (col.getX(), col.getY() + 14.0f, 1.0f, col.getHeight() - 28.0f); }
        const float v = editable ? genes[(size_t) i] : 0.25f;
        const auto c = elementColour (i).withAlpha (editable ? 1.0f : 0.35f);
        const bool hot = editable && (hoverGene == i || dragGene == i);
        drawElementSign (g, i, juce::Rectangle<float> (col.getX() + 16.0f, col.getY() + 12.0f, 12.0f, 12.0f), c);
        g.setColour (editable ? kInk : kDim); g.setFont (font (10.0f, true).withExtraKerningFactor (0.16f));
        g.drawText (poly::element (i).name, juce::Rectangle<float> (col.getX() + 32.0f, col.getY() + 11.0f, cw - 36.0f, 14.0f), juce::Justification::centredLeft, false);
        if (editable)
        {
            g.setColour (hot ? kInk : kDim); g.setFont (font (10.5f, true));
            g.drawText (juce::String (juce::roundToInt (v * 100.0f)), juce::Rectangle<float> (col.getX(), col.getBottom() - 20.0f, cw, 14.0f), juce::Justification::centred, false);
        }
        // the strand: two helices, wider and faster with more of the element
        const float x0 = col.getX() + 12.0f, x1 = col.getRight() - 12.0f, cy = col.getY() + 56.0f;
        const float amp = 3.0f + 16.0f * v, speed = 0.6f + 2.4f * v;
        juce::Path s1, s2;
        for (int k = 0; k <= 48; ++k)
        {
            const float t = (float) k / 48.0f, x = x0 + (x1 - x0) * t;
            const float ph = t * kTau * 2.0f + time * speed + (float) i;
            const float y1 = cy + std::sin (ph) * amp, y2 = cy - std::sin (ph) * amp;
            if (k == 0) { s1.startNewSubPath (x, y1); s2.startNewSubPath (x, y2); } else { s1.lineTo (x, y1); s2.lineTo (x, y2); }
            if (k % 3 == 0) { g.setColour (c.withAlpha (0.22f + 0.25f * std::fabs (std::cos (ph)))); g.drawLine (x, y1, x, y2, 1.0f); }
        }
        g.setColour (c.withAlpha (hot ? 1.0f : 0.85f));
        g.strokePath (s1, juce::PathStrokeType (hot ? 2.0f : 1.5f)); g.strokePath (s2, juce::PathStrokeType (hot ? 2.0f : 1.5f));
    }
    if (! editable)
    {
        g.setColour (kInk.withAlpha (0.8f)); g.setFont (font (11.0f, true).withExtraKerningFactor (0.12f));
        g.drawText (growing ? "DNA OPENS WHEN THE ALEMBIC IS DONE" : "SELECT A LEAF TO SHAPE ITS DNA", kDna.withTrimmedTop (kDna.getHeight() - 22.0f), juce::Justification::centred, false);
    }
}

//==============================================================================
int Main::nodeAt (juce::Point<float> p) const
{
    int best = -2; float bd = 1.0e9f;
    for (auto& l : leaves)
    {
        const float d = l.tip.getDistanceFrom (p);
        if (d < 16.0f && d < bd) { bd = d; best = l.id; }
    }
    if (best >= 0) return best;
    if (p.getDistanceFrom (kC) < 26.0f || juce::Rectangle<float> (kC.x - 7.0f, kC.y - 38.0f, 14.0f, 20.0f).contains (p)) return 0;
    return -2;
}

int Main::geneAt (juce::Point<float> p) const
{
    if (! dnaOpen || ! kDna.contains (p)) return -1;
    return std::clamp ((int) ((p.x - kDna.getX()) / (kDna.getWidth() / (float) poly::kNumElements)), 0, poly::kNumElements - 1);
}

Main::Ctl Main::ctlAt (juce::Point<float> p) const
{
    if (kSampleBox.contains (p)) return cSampleBox;
    if (kGenoBtn.contains (p)) return cGenopatch;
    if (kMutBtn.contains (p)) return cMutate;
    if (kMutAmt.expanded (0.0f, 4.0f).contains (p)) return cMutAmount;
    if (kResetBtn.contains (p)) return cReset;
    if (kGateBtn.contains (p)) return cGate;
    if (kVolume.expanded (0.0f, 4.0f).contains (p)) return cVolume;
    if (kGrab.contains (p)) return cGrab;
    if (kDnaBtn.contains (p)) return cDna;
    return cNone;
}

void Main::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.position;
    hoverCtl = ctlAt (p);
    hoverNode = hasSource ? nodeAt (p) : -2;
    hoverGene = geneAt (p);
    setMouseCursor (hoverCtl != cNone || hoverNode >= 0 ? juce::MouseCursor::PointingHandCursor
                    : hoverGene >= 0 && selectedId > 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void Main::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    dragging = false; dragFrom = -1; dragGene = -1;
    pressCtl = ctlAt (p);
    if (e.mods.isPopupMenu())
    {
        if (pressCtl == cGrab) showExportMenu();
        else if (pressCtl == cNone && ! (dnaOpen && kDna.contains (p)))
            if (const int n = nodeAt (p); n >= 0 && hasSource) showLeafMenu (n);
        pressCtl = cNone; return;
    }

    if (pressCtl == cMutAmount || pressCtl == cVolume)
    {
        dragParamStart = p.x;
        mouseDrag (e);
        return;
    }
    if (pressCtl != cNone) return;

    if (dnaOpen && kDna.contains (p))
    {
        if (const int gi = geneAt (p); gi >= 0 && selectedId > 0 && ! growing) { dragGene = gi; dragGeneStart = genes[(size_t) gi]; }
        return;
    }
    if (const int n = nodeAt (p); n >= 0 && hasSource) { dragFrom = n; dragPos = p; return; }
    if (const int gi = geneAt (p); gi >= 0 && selectedId > 0 && ! growing) { dragGene = gi; dragGeneStart = genes[(size_t) gi]; }
}

void Main::mouseDrag (const juce::MouseEvent& e)
{
    const auto p = e.position;
    auto setParam = [&] (const char* id, float frac)
    {
        if (auto* prm = proc.apvts.getParameter (id)) prm->setValueNotifyingHost (std::clamp (frac, 0.0f, 1.0f));
    };
    if (pressCtl == cMutAmount) { setParam ("chaos", (p.x - kMutAmt.getX()) / kMutAmt.getWidth()); return; }
    if (pressCtl == cVolume)
    {
        // the parameter's own range is -24..+6 dB, linear
        setParam ("volume", (p.x - kVolume.getX()) / kVolume.getWidth()); return;
    }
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
        const float v = std::clamp (dragGeneStart - (float) e.getDistanceFromDragStartY() / 140.0f, 0.0f, 1.0f);
        proc.setElement (selectedId, dragGene, v);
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
    const auto p = e.position;
    const Ctl released = ctlAt (p);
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
    addAndMakeVisible (main);
    setResizable (true, true);
    setResizeLimits (kW * 3 / 4, kH * 3 / 4, kW * 2, kH * 2);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) kW / (double) kH);
    setSize (kW, kH);
    startTimerHz (30);
}

PolymerEditor::~PolymerEditor() { stopTimer(); }

void PolymerEditor::resized()
{
    main.setTransform (juce::AffineTransform::scale ((float) getWidth() / (float) kW));
    main.setBounds (0, 0, kW, kH);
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
