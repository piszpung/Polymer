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

// palette: a botanical drawing
const juce::Colour kPaper (0xfff1ebdf), kRing (0xffe3dac8), kGreen (0xff2f4a32), kThorn (0xff557052),
                   kInk (0xff1c1a17), kRed (0xffc8392b), kMuted (0xff8a8172), kWord (0xff6f675a),
                   kValue (0xff2a2620), kLine (0xffddd3c0), kTrack (0xffcfc4ae), kPaperHi (0xfff7f2e8);

// layout (design pixels)
const juce::Point<float> kC { 450.0f, 300.0f };                    // the seed
constexpr float kTopH = 52.0f, kBarY = 556.0f, kTrackW = 44.0f;
const juce::Rectangle<float> kPlantArea { 0.0f, kTopH, (float) kW, kBarY - kTopH };
const juce::Rectangle<float> kDna { 24.0f, 474.0f, 852.0f, 72.0f };

juce::Font wordFont (bool bold, float size = 11.0f) { return font (size, bold).withExtraKerningFactor (0.16f); }
void drawWord (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> r, juce::Colour c, bool bold = false, float size = 11.0f)
{
    g.setColour (c); g.setFont (wordFont (bold, size));
    g.drawText (t, r, juce::Justification::centredLeft, false);
}
float wordWidth (const juce::String& t, bool bold = false, float size = 11.0f)
{
    return juce::GlyphArrangement::getStringWidth (wordFont (bold, size), t);
}

void dot (juce::Graphics& g, juce::Point<float> c, float r, juce::Colour fill, juce::Colour stroke, float sw = 1.4f)
{
    g.setColour (fill); g.fillEllipse (c.x - r, c.y - r, 2 * r, 2 * r);
    g.setColour (stroke); g.drawEllipse (c.x - r, c.y - r, 2 * r, 2 * r, sw);
}
void ring (juce::Graphics& g, juce::Point<float> c, float r, juce::Colour col, float sw = 1.0f)
{
    g.setColour (col); g.drawEllipse (c.x - r, c.y - r, 2 * r, 2 * r, sw);
}

uint32_t hashId (int id) { uint32_t x = (uint32_t) id * 2654435761u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; return x; }
struct Rnd { uint32_t s; float next() { s = s * 1664525u + 1013904223u; return (float) (s >> 8) / 16777216.0f; } };
float angDiff (float a, float b) { float d = a - b; while (d > 3.14159265f) d -= kTau; while (d < -3.14159265f) d += kTau; return d; }
} // namespace

Look::Look()
{
    setColour (juce::PopupMenu::backgroundColourId, kPaperHi);
    setColour (juce::PopupMenu::textColourId, kInk);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xffe8dfcd));
    setColour (juce::PopupMenu::highlightedTextColourId, kRed);
    setColour (juce::PopupMenu::headerTextColourId, kMuted);
}

void Look::drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging)
{
    const float s = (float) std::min (w, h);
    g.setColour ((over || dragging) ? kInk : kMuted.withAlpha (0.6f));
    for (int i = 1; i <= 2; ++i) { const float k = s * 0.36f * (float) i; g.drawLine ((float) w - k, (float) h - 3.0f, (float) w - 3.0f, (float) h - k, 1.0f); }
}

//==============================================================================
Main::Main (PolymerAudioProcessor& p) : proc (p) { setOpaque (true); layoutBar(); }
Main::~Main() = default;

void Main::sync()
{
    const bool firstSync = lastPlantVersion < 0;
    if (proc.getSampleVersion() != lastSampleVersion)
    {
        lastSampleVersion = proc.getSampleVersion();
        peaks = proc.getPeaks();
        hasSource = proc.hasSource();
        anims.clear();
    }
    const int pv = proc.getPlantVersion();
    if (pv == lastPlantVersion) return;
    lastPlantVersion = pv;
    const auto nv = proc.getNodes();
    selectedId = proc.getSelected();
    genes = proc.getElements (selectedId);
    std::vector<Leaf> old; old.swap (leaves);
    int fresh = 0;
    for (auto& n : nv)
    {
        Leaf l; l.id = n.id; l.parent = n.parent; l.gen = n.generation; l.angle = n.angle; l.length = n.length;
        l.heat = n.heat; l.match = n.match; l.geno = n.genopatch;
        for (auto& o : old) if (o.id == n.id) { l.pts = std::move (o.pts); l.thorns = std::move (o.thorns); l.pathBase = o.pathBase; l.pathTip = o.pathTip; l.flash = o.flash; l.ready = o.ready; l.grow = o.grow; break; }
        if (anims.find (n.id) == anims.end())
        {   // a new branch: its own unsteady growth (sometimes slow, then it speeds up)
            Anim a; Rnd r { hashId (n.id) ^ 0x9e3779b9u };
            a.dur = n.generation <= 1 ? 0.9f + 0.8f * r.next() : 0.55f + 0.5f * r.next();
            a.cum[0] = 0.0f;
            for (int k = 1; k < 9; ++k) { const float v = r.next() < 0.18f ? 0.12f + 0.15f * r.next() : 0.35f + 1.3f * r.next(); a.cum[(size_t) k] = a.cum[(size_t) k - 1] + v; }
            for (auto& c : a.cum) c /= a.cum[8];
            a.age = firstSync ? 1000.0f : -0.25f * r.next() - 0.02f * (float) fresh++;   // branches that come together grow together, a little out of step
            anims[n.id] = a;
            if (firstSync) { l.grow = 1.0f; l.ready = 10.0f; }
        }
        leaves.push_back (std::move (l));
    }
    for (auto it = anims.begin(); it != anims.end();)
    {
        bool found = false; for (auto& l : leaves) if (l.id == it->first) { found = true; break; }
        it = found ? std::next (it) : anims.erase (it);
    }
}

float Main::growOf (const Anim& a) const
{
    const float u = a.age / a.dur;
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    const float x = u * 8.0f; const int k = (int) x; const float f = x - (float) k;
    return a.cum[(size_t) k] + (a.cum[(size_t) k + 1] - a.cum[(size_t) k]) * f;
}

juce::Point<float> Main::toScreen (juce::Point<float> p) const { return kC + (p - kC) * zoom; }
juce::Point<float> Main::toWorld (juce::Point<float> p) const { return kC + (p - kC) / zoom; }
// thick at the seed, thinner the farther the ink has gone (a side branch starts as thick as where it leaves)
float Main::inkWidth (float d) { return 0.75f + 2.9f * std::exp (-d / 150.0f); }

juce::Point<float> Main::posOf (int id) const
{
    if (id <= 0) return kC;
    for (auto& l : leaves) if (l.id == id) return l.tip;
    return kC;
}

// an irregular line: a wandering walk that bends now and then, sometimes sharply, pulled toward its end; small thorns
void Main::buildPath (Leaf& l) const
{
    l.pathBase = l.base; l.pathTip = l.tip;
    l.pts.clear(); l.thorns.clear();
    Rnd r { hashId (l.id) };
    const auto d = l.tip - l.base;
    const float L = d.getDistanceFromOrigin();
    if (L < 1.0f) { l.pts = { l.base, l.tip }; return; }
    const int n = std::max (6, juce::roundToInt (L / (7.0f + 7.0f * r.next())));
    float h = std::atan2 (d.y, d.x) + (r.next() - 0.5f) * 0.9f;
    juce::Point<float> p = l.base;
    l.pts.push_back (p);
    for (int i = 1; i <= n; ++i)
    {
        const float seg = L / (float) n * (0.55f + 0.9f * r.next());
        h += (r.next() - 0.5f) * 0.55f + (r.next() < 0.14f ? (r.next() - 0.5f) * 1.3f : 0.0f);
        const auto to = l.tip - p;
        h += angDiff (std::atan2 (to.y, to.x), h) * (0.18f + 0.3f * r.next());
        p += juce::Point<float> (std::cos (h), std::sin (h)) * seg;
        l.pts.push_back (p);
    }
    const auto err = l.tip - p;
    for (size_t i = 0; i < l.pts.size(); ++i) { const float t = (float) i / (float) n, e = t * t * (3.0f - 2.0f * t); l.pts[i] += err * e; }
    for (int i = 2; i < (int) l.pts.size() - 1; ++i)
        if (r.next() < 0.2f)
        {
            const auto dd = l.pts[(size_t) i + 1] - l.pts[(size_t) i - 1];
            const float a = std::atan2 (dd.y, dd.x) + (r.next() < 0.5f ? 1.0f : -1.0f) * (0.45f + 0.6f * r.next());
            const float len = (3.5f + 5.0f * r.next()) * (l.gen <= 1 ? 1.0f : 0.8f);
            l.thorns.push_back ({ i, l.pts[(size_t) i], l.pts[(size_t) i] + juce::Point<float> (std::cos (a), std::sin (a)) * len });
        }
}

void Main::layoutLeaves()
{
    for (auto& l : leaves)
    {
        l.base = posOf (l.parent);
        l.tip = l.base + juce::Point<float> (std::cos (l.angle), std::sin (l.angle)) * ((l.gen <= 1 ? std::clamp (l.length, 0.32f, 1.0f) : std::clamp (l.length, 0.25f, 1.0f)) * branchLen (l.gen));
        l.startDist = 0.0f;
        for (auto& q : leaves) if (q.id == l.parent) { l.startDist = q.startDist + q.pathLen; break; }
        l.pathLen = l.base.getDistanceFrom (l.tip);
        if (l.pts.empty() || l.pathBase.getDistanceFrom (l.base) > 0.5f || l.pathTip.getDistanceFrom (l.tip) > 0.5f) buildPath (l);
    }
}

// the bottom bar: MUTATE, MUTATION, VOLUME on the left; RESET, DNA, GRAB SAMPLE on the right
void Main::layoutBar()
{
    const float y = kBarY + 11.0f, h = 22.0f;
    float x = 24.0f;
    ctlRect[(size_t) cMutate] = { x, y, wordWidth ("MUTATE 100%", true), h }; x += ctlRect[(size_t) cMutate].getWidth() + 18.0f;
    auto slider = [&] (Ctl c, const char* name, const char* longest)
    {
        const float w = wordWidth (name) + 8.0f + kTrackW + 8.0f + wordWidth (longest);
        ctlRect[(size_t) c] = { x, y, w, h }; x += w + 26.0f;
    };
    slider (cMutAmount, "MUTATION", "100%");
    slider (cVolume, "VOLUME", "-24.0 dB");
    float r = (float) kW - 24.0f;
    auto right = [&] (Ctl c, const char* t, float gapAfter) { const float w = wordWidth (t); r -= w; ctlRect[(size_t) c] = { r, y, w, h }; r -= gapAfter; };
    right (cGrab, "GRAB SAMPLE", 56.0f);      // room for the output meter
    right (cDna, "DNA", 20.0f);
    right (cReset, "RESET", 20.0f);
    ctlRect[(size_t) cSampleBox] = { (float) kW - 24.0f - 300.0f, 14.0f, 300.0f, 26.0f };
    ctlRect[(size_t) cScale] = { 150.0f, 15.0f, wordWidth ("SCALE 200%"), 24.0f };      // in the top bar
}

void Main::advance (float dt)
{
    time += dt;
    sync();
    growing = proc.isGrowing();
    progress = proc.getGrowProgress();
    // a branch grows only once the one it comes from is ready
    for (auto& l : leaves)
    {
        auto& a = anims[l.id];
        bool parentReady = l.parent <= 0;
        if (! parentReady) for (auto& q : leaves) if (q.id == l.parent) { parentReady = q.grow >= 1.0f; break; }
        if (parentReady) a.age += dt;
        l.grow = growOf (a);
        if (l.grow >= 1.0f) l.ready = l.ready < 0.0f ? 0.0f : l.ready + dt;
        l.flash = std::max (0.0f, l.flash - dt * 1.5f);
    }
    layoutLeaves();
    {   // zoom out (smoothly) so every sound stays inside the plant area
        float target = 1.0f;
        for (auto& l : leaves)
        {
            const auto o = l.tip - kC;
            if (std::fabs (o.x) > 1.0f) target = std::min (target, 400.0f / std::fabs (o.x));
            if (std::fabs (o.y) > 1.0f) target = std::min (target, (o.y < 0.0f ? 222.0f : 226.0f) / std::fabs (o.y));
        }
        target = std::max (0.3f, target);
        zoom += (target - zoom) * std::min (1.0f, dt * 2.5f);
    }
    if (proc.getTriggerCount() != lastTrigger)
    {
        lastTrigger = proc.getTriggerCount();
        const int id = proc.getLastTriggerId();
        if (id == 0) seedFlash = 1.0f;
        for (auto& l : leaves) if (l.id == id) l.flash = 1.0f;
    }
    seedFlash = std::max (0.0f, seedFlash - dt * 1.5f);
    errorTimer = std::max (0.0f, errorTimer - dt);
    dnaAnim += ((dnaOpen ? 1.0f : 0.0f) - dnaAnim) * std::min (1.0f, dt * 12.0f);
    level += (std::min (1.0f, proc.takeOutputPeak()) - level) * 0.3f;
    repaint();
}

//==============================================================================
void Main::paint (juce::Graphics& g)
{
    g.fillAll (kPaper);
    drawPlant (g);
    drawTop (g);
    if (dnaAnim > 0.01f) drawDna (g);
    drawBar (g);
}

void Main::drawTop (juce::Graphics& g)
{
    g.setColour (kInk); g.setFont (font (12.5f, true).withExtraKerningFactor (0.34f));
    g.drawText ("POLYMER", juce::Rectangle<float> (24.0f, 14.0f, 200.0f, 26.0f), juce::Justification::centredLeft, false);
    {
        const int pct = juce::roundToInt ((float) getTopLevelComponent()->getWidth() / (float) kW * 100.0f);
        drawWord (g, "SCALE " + juce::String (pct) + "%", ctlRect[(size_t) cScale], hoverCtl == cScale ? kInk : kMuted);
    }

    // the sample: file name and a hairline waveform, top right (click = browse, drop anywhere)
    const auto box = ctlRect[(size_t) cSampleBox];
    const bool hot = dragHover || hoverCtl == cSampleBox;
    const auto wave = juce::Rectangle<float> (box.getRight() - 96.0f, box.getY() + 5.0f, 96.0f, box.getHeight() - 10.0f);
    if (hasSource && ! peaks.empty())
    {
        juce::Path p;
        const float mid = wave.getCentreY(), hh = wave.getHeight() * 0.5f;
        for (size_t i = 0; i < peaks.size(); i += 2)
        {
            const float x = wave.getX() + wave.getWidth() * (float) i / (float) (peaks.size() - 1), h = std::max (0.5f, std::min (1.0f, peaks[i]) * hh);
            p.addRectangle (x, mid - h, 0.8f, 2.0f * h);
        }
        g.setColour ((seedFlash > 0.05f ? kGreen.interpolatedWith (kRed, seedFlash) : kGreen).withAlpha (hot ? 1.0f : 0.8f)); g.fillPath (p);
        g.setColour (hot ? kInk : kMuted); g.setFont (font (11.5f));
        g.drawText (fileName.isNotEmpty() ? fileName : juce::String ("sample"), box.withTrimmedRight (wave.getWidth() + 12.0f), juce::Justification::centredRight, true);
    }
    else
    {
        g.setColour (hot ? kRed : kMuted); g.setFont (wordFont (false));
        g.drawText (errorTimer > 0.0f ? "DROP A SAMPLE FIRST" : "DROP A SAMPLE, OR CLICK TO BROWSE", box, juce::Justification::centredRight, false);
    }

    // what is selected, centred under the top line
    juce::String info;
    if (selectedId == 0) info = hasSource ? "SEED  /  ORIGINAL SAMPLE" : "";
    else for (auto& l : leaves) if (l.id == selectedId)
        info = "SOUND  /  GEN " + juce::String (l.gen) + (l.match >= 0.0f ? "  /  MATCH " + juce::String (juce::roundToInt (l.match)) + "%" : juce::String());
    g.setColour (kMuted); g.setFont (font (10.0f).withExtraKerningFactor (0.2f));
    g.drawText (info, juce::Rectangle<float> (0.0f, kTopH + 4.0f, (float) kW, 14.0f), juce::Justification::centred, false);
}

void Main::drawPlant (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (kPlantArea.toNearestInt());

    // faint orbits, the outer one dotted
    for (int k = 0; k < 3; ++k)
    {
        const float r = branchLen (1) * (k == 0 ? 0.4f : k == 1 ? 0.74f : 1.06f) * zoom;
        juce::Path c; c.addEllipse (kC.x - r, kC.y - r, 2 * r, 2 * r);
        g.setColour (kRing);
        if (k < 2) g.strokePath (c, juce::PathStrokeType (1.0f));
        else { juce::Path dd; const float dl[] = { 1.2f, 5.0f }; juce::PathStrokeType (1.0f).createDashedStroke (dd, c, dl, 2); g.fillPath (dd); }
    }

    // branches: tapered ink with thorns, drawn as far as they have grown
    for (auto& l : leaves)
    {
        if (l.grow <= 0.0f || l.pts.size() < 2) continue;
        const int n = (int) l.pts.size() - 1;
        const float m = (float) n * l.grow;
        const int full = std::min (n, (int) m);
        std::vector<juce::Point<float>> pt (l.pts.begin(), l.pts.begin() + full + 1);
        if (full < n) { const float f = m - (float) full; pt.push_back (l.pts[(size_t) full] + (l.pts[(size_t) full + 1] - l.pts[(size_t) full]) * f); }
        for (auto& q : pt) q = toScreen (q);
        const float w0 = inkWidth (l.startDist);
        juce::Path body; std::vector<juce::Point<float>> left, right;
        for (size_t i = 0; i < pt.size(); ++i)
        {
            const auto a = pt[i > 0 ? i - 1 : 0], b = pt[std::min (pt.size() - 1, i + 1)];
            auto dir = b - a; const float dl = std::max (1.0e-3f, dir.getDistanceFromOrigin()); dir /= dl;
            const float t = std::min (1.0f, (float) i / (float) n), w = inkWidth (l.startDist + t * l.pathLen) * 0.5f;
            const juce::Point<float> nrm (-dir.y * w, dir.x * w);
            left.push_back (pt[i] + nrm); right.push_back (pt[i] - nrm);
        }
        body.startNewSubPath (left[0]);
        for (size_t i = 1; i < left.size(); ++i) body.lineTo (left[i]);
        for (size_t i = right.size(); i-- > 0;) body.lineTo (right[i]);
        body.closeSubPath();
        g.setColour (kGreen); g.fillPath (body);
        g.fillEllipse (pt[0].x - w0 * 0.5f, pt[0].y - w0 * 0.5f, w0, w0);
        g.setColour (kThorn);
        for (auto& th : l.thorns) if ((float) th.i < m) { const auto a = toScreen (th.a); g.drawLine ({ a, a + (th.b - th.a) * (0.6f + 0.4f * zoom) }, l.gen <= 1 ? 1.1f : 0.9f); }
    }

    // sounds: ink circles on paper; the selected one red with a ring; a played one sends out a ripple
    for (auto& l : leaves)
    {
        if (l.ready < 0.0f) continue;
        const bool sel = l.id == selectedId, hov = l.id == hoverNode;
        const float r = dotR (l.gen) * std::min (1.0f, 0.45f + l.ready / 0.18f);
        const auto tp = toScreen (l.tip);
        dot (g, tp, r, sel ? kRed : kPaper, sel ? kRed : kInk, 1.4f);
        if (sel) ring (g, tp, r + 5.0f, kRed, 0.9f);
        else if (hov) ring (g, tp, r + 5.0f, kMuted, 0.9f);
        if (l.flash > 0.01f) ring (g, tp, r + 4.0f + (1.0f - l.flash) * 20.0f, kRed.withAlpha (l.flash), 1.0f);
        if (hov && l.match >= 0.0f)
        {
            g.setColour (kMuted); g.setFont (font (10.0f).withExtraKerningFactor (0.1f));
            g.drawText (juce::String (juce::roundToInt (l.match)) + "%", juce::Rectangle<float> (tp.x + r + 9.0f, tp.y - 7.0f, 60.0f, 14.0f), juce::Justification::centredLeft, false);
        }
    }

    // the seed: a circle with a green core; while the first sounds grow, a red ring fills around it
    {
        const bool sel = selectedId == 0, hov = hoverNode == 0;
        dot (g, kC, 13.0f, kPaper, hasSource ? kInk : kMuted, 1.5f);
        if (hasSource) { const float cr = 4.5f + 2.5f * level + 2.0f * seedFlash; g.setColour (kGreen); g.fillEllipse (kC.x - cr, kC.y - cr, 2 * cr, 2 * cr); }
        if (seedFlash > 0.01f) ring (g, kC, 17.0f + (1.0f - seedFlash) * 22.0f, kRed.withAlpha (seedFlash), 1.0f);
        if (growing)
        {
            ring (g, kC, 26.0f, kRing, 1.8f);
            juce::Path arc; arc.addCentredArc (kC.x, kC.y, 26.0f, 26.0f, 0.0f, 0.0f, kTau * std::max (0.01f, progress), true);
            g.setColour (kRed); g.strokePath (arc, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else if (sel && hasSource) ring (g, kC, 19.0f, kRed, 0.9f);
        else if (hov) ring (g, kC, 19.0f, kMuted, 0.9f);
    }

    // the branch being dragged out
    if (dragging && dragFrom >= 0)
    {
        const auto a = toScreen (posOf (dragFrom));
        int gen = 1; for (auto& l : leaves) if (l.id == dragFrom) gen = l.gen + 1;
        const float r = branchLen (gen) * dragLength * zoom;
        const auto b = a + juce::Point<float> (std::cos (dragAngle), std::sin (dragAngle)) * r;
        juce::Path rg; rg.addEllipse (a.x - r, a.y - r, 2 * r, 2 * r);
        juce::Path dashed; const float dl[] = { 1.5f, 5.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, rg, dl, 2);
        g.setColour (kThorn.withAlpha (0.5f)); g.fillPath (dashed);
        juce::Path line; line.startNewSubPath (a); line.lineTo (b);
        juce::Path dline; const float dl2[] = { 4.0f, 3.0f };
        juce::PathStrokeType (1.2f).createDashedStroke (dline, line, dl2, 2);
        g.setColour (kGreen); g.fillPath (dline);
        ring (g, b, dotR (gen), kRed, 1.3f);
        g.setColour (kRed); g.setFont (font (10.0f));
        g.drawText (juce::String (juce::roundToInt (dragLength * 100.0f)) + "%", juce::Rectangle<float> (b.x + 12.0f, b.y - 7.0f, 50.0f, 14.0f), juce::Justification::centredLeft, false);
    }

    // hints
    juce::String s;
    if (! hasSource) s = "DROP A SAMPLE ANYWHERE TO PLANT A SEED";
    else if (growing) s = "GROWING SOUNDS FROM YOUR SAMPLE  /  CLICK ANY READY ONE TO PLAY IT";
    else if (leaves.empty()) s = "PRESS MUTATE TO GROW SOUNDS FROM YOUR SAMPLE";
    if (s.isNotEmpty() && dnaAnim < 0.5f)
    {
        g.setColour (kMuted); g.setFont (font (10.0f).withExtraKerningFactor (0.2f));
        g.drawText (s, juce::Rectangle<float> (0.0f, kBarY - 30.0f, (float) kW, 14.0f), juce::Justification::centred, false);
    }
}

void Main::drawBar (juce::Graphics& g)
{
    g.setColour (kLine); g.fillRect (24.0f, kBarY, (float) kW - 48.0f, 1.0f);
    auto word = [&] (Ctl c, const juce::String& t, bool on = false)
    {
        const auto r = ctlRect[(size_t) c];
        const bool hot = hoverCtl == c;
        drawWord (g, t, r, hot || on ? kInk : kWord);
        if (on) { g.setColour (kInk); g.fillRect (r.getX(), r.getBottom() - 4.0f, wordWidth (t), 1.0f); }
    };
    auto slider = [&] (Ctl c, const juce::String& name, const juce::String& value, float frac, juce::Colour fill)
    {
        const auto r = ctlRect[(size_t) c];
        const bool hot = hoverCtl == c || pressCtl == c;
        const float nw = wordWidth (name);
        drawWord (g, name, r, hot ? kInk : kMuted);
        const float tx = r.getX() + nw + 8.0f, ty = r.getCentreY();
        g.setColour (kTrack); g.fillRect (tx, ty - 0.5f, kTrackW, 1.0f);
        g.setColour (hot ? kRed : fill); g.fillRect (tx, ty - 1.5f, kTrackW * std::clamp (frac, 0.0f, 1.0f), 3.0f);
        drawWord (g, value, r.withTrimmedLeft (nw + 16.0f + kTrackW), kValue);
    };

    {   // MUTATE: the main action, in red; while the first sounds grow it shows how far
        const auto r = ctlRect[(size_t) cMutate];
        const juce::String t = growing ? "MUTATE " + juce::String (juce::roundToInt (progress * 100.0f)) + "%" : juce::String ("MUTATE");
        drawWord (g, t, r, hoverCtl == cMutate && ! growing ? kRed.darker (0.35f) : kRed, true);
        if (hoverCtl == cMutate && ! growing) { g.setColour (kRed); g.fillRect (r.getX(), r.getBottom() - 4.0f, wordWidth (t, true), 1.0f); }
    }
    const float mut = proc.apvts.getRawParameterValue ("chaos")->load();
    slider (cMutAmount, "MUTATION", juce::String (juce::roundToInt (mut)) + "%", mut / 100.0f, kGreen);
    const float vol = proc.apvts.getRawParameterValue ("volume")->load();
    slider (cVolume, "VOLUME", juce::String (vol, 1) + " dB", (vol + 24.0f) / 30.0f, kGreen);

    word (cReset, "RESET");
    word (cDna, "DNA", dnaOpen);

    // GRAB SAMPLE with a tiny output meter in front of it
    const auto gr = ctlRect[(size_t) cGrab];
    word (cGrab, "GRAB SAMPLE");
    const float lw = 26.0f, lx = gr.getX() - lw - 14.0f, ly = gr.getCentreY() - 0.5f;
    g.setColour (kTrack); g.fillRect (lx, ly, lw, 1.0f);
    const float db = level > 1.0e-6f ? 20.0f * std::log10 (level) : -100.0f;
    g.setColour (db > -1.0f ? kRed : kGreen); g.fillRect (lx, ly - 1.0f, lw * std::clamp ((db + 48.0f) / 48.0f, 0.0f, 1.0f), 3.0f);
}

void Main::drawDna (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.setOpacity (dnaAnim);
    g.addTransform (juce::AffineTransform::translation (0.0f, (1.0f - dnaAnim) * 16.0f));
    g.setColour (kPaper.withAlpha (0.96f)); g.fillRect (kDna.expanded (24.0f, 8.0f).withBottom (kBarY));
    g.setColour (kLine); g.fillRect (kDna.getX(), kDna.getY() - 8.0f, kDna.getWidth(), 1.0f);
    const bool editable = selectedId > 0 && ! growing;
    const float cw = kDna.getWidth() / (float) poly::kNumElements;
    for (int i = 0; i < poly::kNumElements; ++i)
    {
        const auto col = juce::Rectangle<float> (kDna.getX() + cw * (float) i, kDna.getY(), cw, kDna.getHeight()).reduced (10.0f, 6.0f);
        const float v = editable ? genes[(size_t) i] : 0.0f;
        const bool hot = editable && (hoverGene == i || dragGene == i);
        drawWord (g, poly::element (i).name, col.withHeight (16.0f), editable ? (hot ? kInk : kMuted) : kMuted.withAlpha (0.5f), false, 10.5f);
        if (editable)
        {
            g.setColour (kValue); g.setFont (font (18.0f));
            g.drawText (juce::String (juce::roundToInt (v * 100.0f)), col.withTrimmedTop (18.0f).withHeight (24.0f), juce::Justification::centredLeft, false);
        }
        const float y = col.getBottom() - 6.0f;
        g.setColour (kTrack); g.fillRect (col.getX(), y, col.getWidth(), 1.0f);
        if (editable)
        {
            g.setColour (hot ? kRed : kGreen); g.fillRect (col.getX(), y - 0.5f, col.getWidth() * v, 2.0f);
            dot (g, { col.getX() + col.getWidth() * v, y + 0.5f }, 3.5f, hot ? kRed : kPaper, hot ? kRed : kGreen, 1.2f);
        }
    }
    if (! editable)
    {
        g.setColour (kMuted); g.setFont (font (10.5f).withExtraKerningFactor (0.2f));
        g.drawText (growing ? "DNA OPENS WHEN THE PLANT HAS GROWN" : "SELECT A SOUND TO SHAPE ITS DNA", kDna.withTrimmedTop (22.0f).withHeight (20.0f), juce::Justification::centred, false);
    }
}

//==============================================================================
int Main::nodeAt (juce::Point<float> p) const
{
    if (! kPlantArea.contains (p) || (dnaOpen && p.y > kDna.getY() - 8.0f)) return -2;
    int best = -2; float bd = 1.0e9f;
    for (auto& l : leaves)
    {
        if (l.ready < 0.0f) continue;      // not grown yet: not playable yet
        const float d = toScreen (l.tip).getDistanceFrom (p);
        if (d < dotR (l.gen) + 8.0f && d < bd) { bd = d; best = l.id; }
    }
    if (best >= 0) return best;
    if (p.getDistanceFrom (kC) < 18.0f) return 0;
    return -2;
}

int Main::geneAt (juce::Point<float> p) const
{
    if (! dnaOpen || ! kDna.contains (p)) return -1;
    return std::clamp ((int) ((p.x - kDna.getX()) / (kDna.getWidth() / (float) poly::kNumElements)), 0, poly::kNumElements - 1);
}

Main::Ctl Main::ctlAt (juce::Point<float> p) const
{
    for (int c = 1; c < kNumCtl; ++c) if (ctlRect[(size_t) c].expanded (4.0f, 3.0f).contains (p)) return (Ctl) c;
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
    if (pressCtl == cMutAmount) { setParam ("chaos", dragValueStart + dx * fine / 160.0f); return; }
    if (pressCtl == cVolume)    { setParam ("volume", dragValueStart + dx * fine / 160.0f); return; }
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
        const auto d = toWorld (p) - a;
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
            case cMutate:    if (! hasSource) errorTimer = 2.5f; else proc.pressMutate(); break;
            case cReset:     if (! growing) proc.resetPlant(); break;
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
    if (id == 0) m.addItem (1, "Play the sample");
    else
    {
        m.addItem (1, "Play");
        m.addItem (4, "Mutate from here", ! growing);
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
