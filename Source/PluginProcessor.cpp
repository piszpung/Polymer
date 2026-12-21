#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout PolymerAudioProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    // (the id "chaos" is kept from earlier versions: it is now how far MUTATE moves the sound)
    p.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "chaos", 1 }, "Mutation", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 45.0f,
        AudioParameterFloatAttributes().withLabel ("%")));
    p.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { "volume", 2 }, "Volume", NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));
    return { p.begin(), p.end() };
}

PolymerAudioProcessor::PolymerAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    pMutation = apvts.getRawParameterValue ("chaos");
    pVolume = apvts.getRawParameterValue ("volume");
    formats.registerBasicFormats();
    net.load (BinaryData::alembic_net_pnet, (size_t) BinaryData::alembic_net_pnetSize);   // without it the Alembic still works, from scratch
    worker.startThread (juce::Thread::Priority::low);
}

PolymerAudioProcessor::~PolymerAudioProcessor()
{
    worker.stopThread (10000);
}

bool PolymerAudioProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() && l.getMainInputChannelSet().isDisabled();
}

void PolymerAudioProcessor::prepareToPlay (double sr, int)
{
    hostRate = sr;
    sampler.prepare (sr);
    synth.prepare (sr);
    auditionVoice = -1;
    lastVol = -1.0f;
}

//==============================================================================
void PolymerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    const int n = buffer.getNumSamples();
    if (n <= 0 || buffer.getNumChannels() < 2) { midi.clear(); return; }
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getWritePointer (1);

    const poly::Sound* sample = activeSample.load();
    const int sel = selectedForAudio.load();

    if (const int a = auditionReq.exchange (0))
    {
        sampler.stopAudition();
        synth.releaseVoice (auditionVoice, auditionAge);
        if (a == 1 && sample != nullptr) sampler.noteOn (60, 0.9f, sample, true);
        if (a == 2)
        {
            auditionVoice = synth.noteOn (activePatch.load(), 60, 0.85f);
            auditionAge = synth.ageOf (auditionVoice);
            auditionVoiceLeft = (int) (hostRate * juce::jlimit (0.25, 2.0, (double) holdSecondsForAudio.load()));
        }
        lastTriggerId.store (sel);
        triggerCount.fetch_add (1);
    }

    switch (previewCmd.exchange (0))
    {
        case 1:
            sampler.stopAudition();
            synth.releaseVoice (auditionVoice, auditionAge);
            auditionVoice = synth.noteOn (activePatch.load(), 60, 0.85f);
            auditionAge = synth.ageOf (auditionVoice);
            auditionVoiceLeft = 1 << 30; previewOn = true; previewSeen = previewVersion.load();
            break;
        case 3:
            if (previewOn) { synth.releaseVoice (auditionVoice, auditionAge); auditionVoice = -1; previewOn = false; }
            break;
        default: break;
    }
    if (previewOn && previewVersion.load() != previewSeen)
    {
        previewSeen = previewVersion.load();
        synth.retuneVoice (auditionVoice, auditionAge, activePatch.load());
    }

    auto renderTo = [&] (int from, int to)
    {
        if (to <= from) return;
        sampler.render (L + from, R + from, to - from);
        synth.render (L + from, R + from, to - from);
    };

    constexpr float bendRange = 2.0f;           // the usual +/- 2 semitones
    int pos = 0;
    for (const auto meta : midi)
    {
        const int t = juce::jlimit (0, n, meta.samplePosition);
        renderTo (pos, t); pos = std::max (pos, t);
        const auto m = meta.getMessage();
        if (m.isNoteOn() && hasAudioSource.load())
        {
            const int note = m.getNoteNumber();
            if (sample != nullptr) sampler.noteOn (note, m.getFloatVelocity(), sample, false);
            else synth.noteOn (activePatch.load(), note, m.getFloatVelocity());
            lastTriggerId.store (sel);
            triggerCount.fetch_add (1);
        }
        else if (m.isNoteOff()) { const int note = m.getNoteNumber(); sampler.noteOff (note, false); synth.noteOff (note); }   // the sample plays to its end
        else if (m.isController() && m.getControllerNumber() == 64) synth.setPedal (m.getControllerValue() >= 64);
        else if (m.isAllNotesOff() || m.isAllSoundOff()) { sampler.allOff(); synth.releaseAll(); }
        else if (m.isPitchWheel())
        {
            const float b = (float) (m.getPitchWheelValue() - 8192) / 8192.0f * bendRange;
            sampler.setPitchBend (b); synth.setPitchBend (b);
        }
    }
    renderTo (pos, n);

    if (auditionVoice >= 0)
    {
        auditionVoiceLeft -= n;
        if (auditionVoiceLeft <= 0) { synth.releaseVoice (auditionVoice, auditionAge); auditionVoice = -1; }
    }

    const float vol = juce::Decibels::decibelsToGain (pVolume->load());
    float pk = 0.0f, gain = (lastVol < 0.0f ? vol : lastVol) * 0.8f;
    const float step = (vol * 0.8f - gain) / (float) n;
    lastVol = vol;
    for (int i = 0; i < n; ++i)
    {
        gain += step;
        L[i] = poly::softClip (L[i] * gain); R[i] = poly::softClip (R[i] * gain);
        pk = std::max (pk, std::max (std::fabs (L[i]), std::fabs (R[i])));
    }
    outPeak.store (std::max (outPeak.load (std::memory_order_relaxed), pk), std::memory_order_relaxed);
    midi.clear();
}

//==============================================================================
// The plant
//==============================================================================
PolymerAudioProcessor::Node* PolymerAudioProcessor::findLocked (int id)
{
    for (auto& nd : nodes) if (nd.id == id) return &nd;
    return nullptr;
}
const PolymerAudioProcessor::Node* PolymerAudioProcessor::findLocked (int id) const
{
    for (auto& nd : nodes) if (nd.id == id) return &nd;
    return nullptr;
}

float PolymerAudioProcessor::heatOf (const poly::Patch& p)
{
    // FIRE and AIR make it hot, WATER and EARTH cool
    return std::clamp (0.5f + 0.9f * (poly::elementValue (p, 0) - 0.5f) + 0.3f * (p.g[poly::gCutoff] - 0.5f) - 0.3f * (poly::elementValue (p, 3) - 0.5f), 0.0f, 1.0f);
}

void PolymerAudioProcessor::applySelectionLocked()
{
    const Node* nd = findLocked (selected);
    if (nd == nullptr || selected == 0) { selected = 0; activeSample.store (source.get()); }
    else { activePatch.store (nd->patch); activeSample.store (nullptr); }
    selectedForAudio.store (selected);
}

void PolymerAudioProcessor::pruneLocked()
{
    while ((int) nodes.size() - 1 > kMaxNodes)
    {
        // protected: the seed, the selected branch and everything it grew from
        std::vector<int> prot { 0 };
        for (int id = selected; id > 0;) { prot.push_back (id); const Node* nd = findLocked (id); id = nd ? nd->parent : 0; }
        int victim = -1;
        for (auto& nd : nodes)
        {
            if (nd.id == 0 || std::find (prot.begin(), prot.end(), nd.id) != prot.end()) continue;
            bool leaf = true;
            for (auto& o : nodes) if (o.parent == nd.id) { leaf = false; break; }
            if (leaf) { victim = nd.id; break; }   // oldest leaf first (nodes are in creation order)
        }
        if (victim < 0) break;
        nodes.erase (std::remove_if (nodes.begin(), nodes.end(), [victim] (const Node& x) { return x.id == victim; }), nodes.end());
    }
}

namespace
{
bool encodeFlac16 (const poly::Audio& src, juce::MemoryBlock& block)
{
    juce::AudioBuffer<float> buf (2, src.size());
    for (int c = 0; c < 2; ++c) std::copy (src.ch[c].begin(), src.ch[c].end(), buf.getWritePointer (c));
    block.reset();
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::MemoryOutputStream> (block, false);
    auto w = flac.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (src.sr).withNumChannels (2)
                                         .withBitsPerSample (16).withQualityOptionIndex (5));
    if (! w) return false;
    const bool ok = w->writeFromAudioSampleBuffer (buf, 0, src.size());
    w.reset();
    return ok && block.getSize() > 0;
}

bool decodeFlac (const juce::MemoryBlock& block, poly::Audio& a)
{
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatReader> reader (flac.createReaderFor (new juce::MemoryInputStream (block, false), true));
    if (reader == nullptr || reader->lengthInSamples < 64) return false;
    const int n = (int) reader->lengthInSamples;
    juce::AudioBuffer<float> buf (2, n);
    reader->read (&buf, 0, n, 0, true, true);
    a.sr = reader->sampleRate;
    a.resize (n);
    std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, a.ch[0].begin());
    std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, a.ch[1].begin());
    return true;
}

juce::String genesToString (const poly::Patch& p)
{
    juce::StringArray s;
    for (float v : p.g) s.add (juce::String (v, 4));
    return s.joinIntoString (",");
}
bool genesFromString (const juce::String& str, poly::Patch& p)
{
    juce::StringArray s; s.addTokens (str, ",", "");
    if (s.size() != poly::kGenes && s.size() != poly::kGenesV6 && s.size() != poly::kGenesV7) return false;   // older projects: the new genes stay off
    for (int i = 0; i < s.size(); ++i) p.g[(size_t) i] = juce::jlimit (0.0f, 1.0f, s[i].getFloatValue());
    return true;
}
} // namespace

void PolymerAudioProcessor::setSource (poly::Audio&& a, bool wasTrimmed, const juce::MemoryBlock* encoded)
{
    juce::MemoryBlock block;
    if (encoded != nullptr) block = *encoded;
    else for (auto& c : a.ch) for (auto& v : c) v = std::clamp (v, -1.0f, 1.0f);
    if (encoded == nullptr && ! encodeFlac16 (a, block)) block.reset();
    poly::Audio dec;
    if (block.getSize() > 0 && decodeFlac (block, dec)) a = std::move (dec);
    else block.reset();
    const float rms = poly::activeRms (a);
    const poly::Target t = poly::makeTarget (a);

    auto snd = std::make_shared<poly::Sound>();
    snd->id = 0; snd->audio = std::move (a);
    snd->seconds = (float) (snd->audio.size() / snd->audio.sr);
    snd->peaks = poly::makePeaks (snd->audio);
    {
        const juce::ScopedLock sl (lock);
        ++epoch;                                   // a running Alembic is dropped
        if (source) { source->retired.store (true); oldSources.emplace_back (source, juce::Time::getMillisecondCounter()); }
        source = snd;
        nodes.clear();
        Node seed; seed.id = 0; seed.parent = -1; nodes.push_back (seed);
        selected = 0; nextId = 1;
        refRms = rms;
        holdSeconds = t.valid() ? (float) (t.hold / poly::Target::kRate) : 1.0f;
        rootGuess = t.valid() ? t.root : 0.0f;
        // what branches grown straight from the seed start from (before any ALEMBIC): the network's guess at once,
        // refined in the background for about a second
        seedBase = poly::Patch(); seedBase.root = rootGuess;
        if (t.valid() && net.ready()) seedBase = net.guess (t);
        poly::calibrateLevel (seedBase, rms);
        holdSecondsForAudio.store (holdSeconds);
        sourceFlac = std::move (block);
        sourcePeaks = snd->peaks;
        applySelectionLocked();
    }
    hasAudioSource.store (true);
    growRequest.store (false);
    seedRequest.store (true);
    worker.notify();
    trimmed.store (wasTrimmed);
    sampleVersion.fetch_add (1);
    bump();
}

bool PolymerAudioProcessor::startAlembic (int fromId)
{
    {
        const juce::ScopedLock sl (lock);
        if (source == nullptr || growing.load()) return false;
        if (fromId > 0 && findLocked (fromId) == nullptr) return false;
        ++epoch;
        growFrom = fromId;
        if (fromId == 0) { nodes.resize (1); selected = 0; applySelectionLocked(); }   // a new plant
    }
    growProgress.store (0.0f);
    growing.store (true);
    growRequest.store (true);
    bump();
    worker.notify();
    return true;
}

poly::Patch PolymerAudioProcessor::branchPatchLocked (int parentId, float angle, float length) const
{
    const Node* parent = findLocked (parentId);
    if (parent == nullptr) return {};
    // the seed has no patch of its own: its branches start from the best Alembic result (or a neutral patch)
    poly::Patch base = parent->patch;
    if (parent->id == 0)
    {
        const Node* best = nullptr;
        for (auto& nd : nodes) if (nd.geno && nd.parent == 0 && (best == nullptr || nd.match > best->match)) best = &nd;
        if (best) base = best->patch;
        else base = seedBase;   // no ALEMBIC yet: start from the quick guess of the sample (not a plain saw)
    }
    return poly::mutate (base, (uint32_t) (parentId * 7919 + 17), angle, std::clamp (length, 0.0f, 1.0f));
}

void PolymerAudioProcessor::previewBranch (int parentId, float angle, float length)
{
    bool start;
    {
        const juce::ScopedLock sl (lock);
        if (source == nullptr || findLocked (parentId) == nullptr) return;
        poly::Patch p = branchPatchLocked (parentId, angle, length);
        if (const Node* par = findLocked (parentId); par != nullptr && par->id > 0) p.level = par->patch.level;   // calibrated on release
        else poly::calibrateLevel (p, refRms, 0.3f);
        activePatch.store (p);
        activeSample.store (nullptr);
        start = ! previewActive;
        previewActive = true;
    }
    if (start) previewCmd.store (1);
    previewVersion.fetch_add (1);
}

void PolymerAudioProcessor::endPreview()
{
    {
        const juce::ScopedLock sl (lock);
        if (! previewActive) return;
        previewActive = false;
        applySelectionLocked();
    }
    previewCmd.store (3);
}

void PolymerAudioProcessor::deleteBranch (int id)
{
    {
        const juce::ScopedLock sl (lock);
        if (id <= 0 || findLocked (id) == nullptr) return;
        std::vector<int> gone { id };
        for (bool more = true; more;)
        {
            more = false;
            for (auto& nd : nodes)
                if (std::find (gone.begin(), gone.end(), nd.id) == gone.end() && std::find (gone.begin(), gone.end(), nd.parent) != gone.end())
                { gone.push_back (nd.id); more = true; }
        }
        nodes.erase (std::remove_if (nodes.begin(), nodes.end(), [&] (const Node& n) { return std::find (gone.begin(), gone.end(), n.id) != gone.end(); }), nodes.end());
        if (std::find (gone.begin(), gone.end(), selected) != gone.end()) selected = 0;
        applySelectionLocked();
    }
    bump();
}

void PolymerAudioProcessor::keepOnly (int id)
{
    {
        const juce::ScopedLock sl (lock);
        if (id <= 0 || findLocked (id) == nullptr) return;
        std::vector<int> keep { 0 };
        for (int a = id; a > 0;) { keep.push_back (a); const Node* nd = findLocked (a); a = nd ? nd->parent : 0; }   // the way to it
        std::vector<int> sub { id };                                                                             // what grew from it
        for (size_t k = 0; k < sub.size(); ++k)
            for (auto& nd : nodes) if (nd.parent == sub[k]) sub.push_back (nd.id);
        keep.insert (keep.end(), sub.begin(), sub.end());
        nodes.erase (std::remove_if (nodes.begin(), nodes.end(), [&] (const Node& n) { return std::find (keep.begin(), keep.end(), n.id) == keep.end(); }), nodes.end());
        selected = id;
        applySelectionLocked();
    }
    bump();
}

// what a branch's length shows: mostly how far the sound really moved, partly how far it was asked to go
static float shownLength (float asked, float diff)
{
    const float wobble = 0.65f + 0.75f * juce::Random::getSystemRandom().nextFloat();   // a little chance, so no two look alike
    return std::clamp ((0.3f * asked + 0.7f * (0.2f + 1.1f * diff)) * wobble, 0.22f, 1.0f);
}

int PolymerAudioProcessor::growBranch (int parentId, float angle, float length)
{
    poly::Patch child, parentPatch;
    bool fromSeed;
    {
        const juce::ScopedLock sl (lock);
        const Node* parent = findLocked (parentId);
        if (parent == nullptr || source == nullptr) return -1;
        child = branchPatchLocked (parentId, angle, length);
        parentPatch = parent->patch;
        fromSeed = parent->id == 0;
    }
    float shown = std::clamp (length, 0.05f, 1.0f);
    if (! fromSeed) shown = shownLength (shown, soundDifference (parentPatch, child));   // the branch shows how far the sound really moved
    int id = -1;
    {
        const juce::ScopedLock sl (lock);
        const Node* parent = findLocked (parentId);
        if (parent == nullptr || source == nullptr) return -1;
        previewActive = false;
        id = nextId++;
        poly::calibrateLevel (child, refRms);
        Node nd; nd.id = id; nd.parent = parentId; nd.gen = parent->gen + 1; nd.patch = child;
        nd.angle = angle; nd.length = shown;
        nodes.push_back (nd);
        selected = id;
        pruneLocked();
        applySelectionLocked();
    }
    previewCmd.store (3);
    auditionReq.store (2);
    bump();
    return id;
}

void PolymerAudioProcessor::mutate()
{
    int parent;
    float base;
    juce::Random r;
    { const juce::ScopedLock sl (lock); parent = selected; base = r.nextFloat() * 6.2831853f; if (const Node* p = findLocked (parent); p != nullptr && p->id > 0) base = p->angle; }
    const float len = 0.12f + 0.85f * pMutation->load() * 0.01f;
    const int count = kMutateMin + r.nextInt (kMutateMax - kMutateMin + 1);
    const float fan = parent == 0 ? 6.2831853f * (1.0f - 1.0f / (float) count) : (float) (count - 1) * (0.55f + 0.15f * r.nextFloat());   // room between the new branches
    int last = -1;
    for (int i = 0; i < count; ++i)
    {
        const float a = base + ((float) i / (float) (count - 1) - 0.5f) * fan + (r.nextFloat() - 0.5f) * 0.3f;
        last = growBranch (parent, a, len * (0.75f + 0.5f * r.nextFloat()));
    }
    if (last >= 0) select (last, true);
}

void PolymerAudioProcessor::select (int id, bool audition)
{
    bool isSeed;
    {
        const juce::ScopedLock sl (lock);
        if (findLocked (id) == nullptr) return;
        selected = id;
        applySelectionLocked();
        isSeed = id == 0;
    }
    if (audition) auditionReq.store (isSeed ? 1 : 2);
    bump();
}

void PolymerAudioProcessor::auditionSelected()
{
    const juce::ScopedLock sl (lock);
    auditionReq.store (selected == 0 ? 1 : 2);
}

bool PolymerAudioProcessor::hasSource() const { const juce::ScopedLock sl (lock); return source != nullptr; }
int  PolymerAudioProcessor::getSelected() const { const juce::ScopedLock sl (lock); return selected; }

std::vector<NodeView> PolymerAudioProcessor::getNodes() const
{
    std::vector<NodeView> out;
    const juce::ScopedLock sl (lock);
    for (auto& nd : nodes)
        if (nd.id > 0) out.push_back ({ nd.id, nd.parent, nd.gen, nd.angle, nd.length, heatOf (nd.patch), nd.match, nd.geno });
    return out;
}

std::vector<float> PolymerAudioProcessor::getPeaks() const { const juce::ScopedLock sl (lock); return sourcePeaks; }
float PolymerAudioProcessor::getSourceSeconds() const { const juce::ScopedLock sl (lock); return source ? source->seconds : 0.0f; }

void PolymerAudioProcessor::resetPlant()
{
    {
        const juce::ScopedLock sl (lock);
        if (source == nullptr) return;
        ++epoch;
        nodes.resize (1);
        selected = 0;
        applySelectionLocked();
    }
    growRequest.store (false);
    bump();
}

std::array<float, poly::kNumElements> PolymerAudioProcessor::getElements (int id) const
{
    std::array<float, poly::kNumElements> e {};
    e.fill (0.5f);
    const juce::ScopedLock sl (lock);
    if (const Node* nd = findLocked (id); nd != nullptr && id > 0)
        for (int i = 0; i < poly::kNumElements; ++i) e[(size_t) i] = poly::elementValue (nd->patch, i);
    return e;
}

bool PolymerAudioProcessor::canEdit (int id) const { const juce::ScopedLock sl (lock); return id > 0 && findLocked (id) != nullptr && ! growing.load(); }

void PolymerAudioProcessor::setElement (int id, int element, float value)
{
    {
        const juce::ScopedLock sl (lock);
        Node* nd = findLocked (id);
        if (nd == nullptr || id == 0) return;
        poly::setElement (nd->patch, element, value);
        poly::calibrateLevel (nd->patch, refRms, 0.4f);
        nd->match = -1.0f;                       // edited by hand: no longer the Alembic result
        if (selected == id) applySelectionLocked();
    }
    bump();
}

namespace
{
juce::File defaultExportDir() { return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Polymer exports"); }
juce::File settingsFile() { return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Polymer").getChildFile ("settings.xml"); }
juce::String readLastExportDir()
{
    if (auto xml = juce::XmlDocument::parse (settingsFile())) return xml->getStringAttribute ("exportDir");
    return {};
}
void writeLastExportDir (const juce::String& path)
{
    juce::XmlElement xml ("PolymerSettings");
    xml.setAttribute ("exportDir", path);
    const auto f = settingsFile();
    f.getParentDirectory().createDirectory();
    xml.writeTo (f);
}
} // namespace

juce::File PolymerAudioProcessor::getExportDir() const
{
    juce::String p;
    { const juce::ScopedLock sl (lock); p = exportDirPath; }
    if (p.isEmpty()) p = readLastExportDir();
    return p.isNotEmpty() ? juce::File (p) : defaultExportDir();
}

void PolymerAudioProcessor::setExportDir (const juce::File& d)
{
    { const juce::ScopedLock sl (lock); exportDirPath = d.getFullPathName(); }
    writeLastExportDir (d.getFullPathName());
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

juce::String PolymerAudioProcessor::getExportDirName() const
{
    const auto d = getExportDir();
    return d.getFileName().isNotEmpty() ? d.getFileName() : d.getFullPathName();
}

juce::File PolymerAudioProcessor::exportSound (int id, const juce::String& baseName) const
{
    // the audio to write: the sample itself, or the branch's patch played at note 60 (key held as long as in the sample)
    juce::AudioBuffer<float> buf;
    double sr = 44100.0;
    {
        const juce::ScopedLock sl (lock);
        const Node* nd = findLocked (id);
        if (nd == nullptr || source == nullptr) return {};
        if (id == 0)
        {
            sr = source->audio.sr;
            buf.setSize (2, source->audio.size());
            for (int ch = 0; ch < 2; ++ch) std::copy (source->audio.ch[ch].begin(), source->audio.ch[ch].end(), buf.getWritePointer (ch));
        }
        else
        {
            sr = 48000.0;
            std::vector<float> L, R;
            const int hold = (int) (std::max (0.15f, holdSeconds) * sr);
            poly::renderPatchLive (nd->patch, sr, 60, hold, hold + (int) (5.0 * sr), L, R, 3);
            float pk = 0.0f; for (size_t i = 0; i < L.size(); ++i) pk = std::max (pk, std::max (std::fabs (L[i]), std::fabs (R[i])));
            if (pk < 1.0e-6f) return {};
            int last = (int) L.size() - 1;
            while (last > hold && std::fabs (L[(size_t) last]) < pk * 1.0e-3f && std::fabs (R[(size_t) last]) < pk * 1.0e-3f) --last;
            const int len = std::min ((int) L.size(), last + (int) (0.02 * sr));
            buf.setSize (2, len);
            const float g = pk > 0.98f ? 0.98f / pk : 1.0f;
            for (int i = 0; i < len; ++i)
            {
                const float fade = i > len - 256 ? (float) (len - i) / 256.0f : 1.0f;
                buf.setSample (0, i, L[(size_t) i] * g * fade); buf.setSample (1, i, R[(size_t) i] * g * fade);
            }
        }
    }

    auto dir = getExportDir();
    if (! dir.createDirectory().wasOk())
    {
        dir = defaultExportDir();
        if (! dir.createDirectory().wasOk()) return {};
    }
    juce::String name = juce::File::createLegalFileName (baseName.isNotEmpty() ? baseName : juce::String ("Polymer"));
    name += id == 0 ? juce::String ("_original") : "_branch" + juce::String (id);
    name += "_" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S");
    auto file = dir.getChildFile (name + ".wav");
    for (int k = 2; file.existsAsFile(); ++k) file = dir.getChildFile (name + "_" + juce::String (k) + ".wav");

    std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream> (file);
    if (! static_cast<juce::FileOutputStream*> (out.get())->openedOk()) return {};
    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
    if (! w) return {};
    const bool ok = w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
    w.reset();
    return ok && file.existsAsFile() ? file : juce::File();
}

bool PolymerAudioProcessor::waitUntilIdle (int timeoutMs) const
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (juce::Time::getMillisecondCounter() < end)
    {
        if (! growing.load() && ! growRequest.load()) return true;
        juce::Thread::sleep (10);
    }
    return ! growing.load();
}

//==============================================================================
bool PolymerAudioProcessor::loadSampleFile (const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate < 8000.0 || reader->lengthInSamples < 64) return false;

    const juce::int64 maxN = (juce::int64) (poly::kMaxSeconds * reader->sampleRate);
    const bool wasTrimmed = reader->lengthInSamples > maxN;
    const int n = (int) std::min<juce::int64> (reader->lengthInSamples, maxN);

    juce::AudioBuffer<float> buf (2, n);
    buf.clear();
    reader->read (&buf, 0, n, 0, true, true);
    if (reader->numChannels == 1) buf.copyFrom (1, 0, buf, 0, 0, n);

    poly::Audio a;
    a.sr = reader->sampleRate;
    a.resize (n);
    std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, a.ch[0].begin());
    std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, a.ch[1].begin());
    if (poly::activeRms (a) < 1e-5f) return false;     // silence

    setSource (std::move (a), wasTrimmed);
    select (0, true);
    return true;
}

//==============================================================================
// Alembic worker
//==============================================================================
void PolymerAudioProcessor::refineSeedBase (juce::Thread& t)
{
    poly::Audio src; poly::Patch start; int ep; float ref;
    { const juce::ScopedLock sl (lock); if (source == nullptr) return; src = source->audio; start = seedBase; ep = epoch; ref = refRms; }
    const poly::Target target = poly::makeTarget (src);
    if (! target.valid()) return;
    poly::Search search (target, 4242, nullptr, &start);
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    for (int r = 0; r < 12 && ! t.threadShouldExit() && ! growRequest.load(); ++r)
    {
        search.round();
        if (r >= 1 && juce::Time::getMillisecondCounterHiRes() - t0 > 1500.0) break;
    }
    int bi = 0; for (int k = 1; k < poly::Search::kIslands; ++k) if (search.island (k).d < search.island (bi).d) bi = k;
    poly::Patch best = search.island (bi).best;
    const juce::ScopedLock sl (lock);
    if (ep == epoch) { seedBase = best; (void) ref; }
}

void PolymerAudioProcessor::workerLoop (juce::Thread& t)
{
    while (! t.threadShouldExit())
    {
        {   // old samples can go once no voice plays them any more (retired voices fade out within 5 ms)
            std::vector<std::shared_ptr<poly::Sound>> dead;
            {
                const juce::ScopedLock sl (lock);
                const auto now = juce::Time::getMillisecondCounter();
                for (size_t i = 0; i < oldSources.size();)
                    if (now - oldSources[i].second > 4000u) { dead.push_back (std::move (oldSources[i].first)); oldSources.erase (oldSources.begin() + (long) i); }
                    else ++i;
            }
        }
        if (seedRequest.exchange (false)) refineSeedBase (t);
        if (! growRequest.exchange (false)) { t.wait (200); continue; }
        int ep, from;
        { const juce::ScopedLock sl (lock); ep = epoch; from = growFrom; }
        runAlembic (t, ep, from);
        growing.store (false);
        growProgress.store (1.0f);
        bump();
    }
}

// How different a sound is from the one it grew from, by ear (0 = the same .. 1 = nothing alike): the parent is rendered
// and analysed like a sample, and the child is measured against it the way the Alembic measures against the sample.
float PolymerAudioProcessor::soundDifference (const poly::Patch& parent, const poly::Patch& child)
{
    const double sr = poly::Target::kRate;
    std::vector<float> L, R;
    poly::renderPatch (parent, sr, 60, (int) (0.45 * sr), (int) (0.9 * sr), L, R, 11);
    poly::Audio a; a.sr = sr; a.ch[0] = L; a.ch[1] = R;
    const poly::Target t = poly::makeTarget (a);
    if (! t.valid()) return 0.5f;
    poly::Evaluator ev (t);
    poly::Patch c = child;
    return std::clamp (1.0f - poly::Evaluator::matchPercent (ev.distance (c)) / 100.0f, 0.0f, 1.0f);
}

bool PolymerAudioProcessor::plantIsEmpty() const
{
    const juce::ScopedLock sl (lock);
    for (auto& nd : nodes) if (nd.id > 0) return false;
    return true;
}

void PolymerAudioProcessor::pressMutate()
{
    if (! hasSource() || growing.load()) return;
    if (plantIsEmpty()) startAlembic (0); else mutate();
}

// The first MUTATE: six searches race to sound like the sample. At irregular moments the best unfinished one is
// polished and becomes a sound on the plant (ready to play from then on, it never changes again); its variations
// (mutations kept only when they still resemble the sample, MUTATION % sets how far they go) follow a moment later.
void PolymerAudioProcessor::growFirst (juce::Thread& t, int ep)
{
    poly::Audio src;
    { const juce::ScopedLock sl (lock); if (ep != epoch || source == nullptr) return; src = source->audio; }
    const poly::Target target = poly::makeTarget (src);
    if (! target.valid()) return;
    poly::Patch hint;
    const bool useHint = net.ready();
    if (useHint) hint = net.guess (target);
    juce::Random rnd ((juce::int64) juce::Time::currentTimeMillis());
    poly::Search search (target, (uint64_t) juce::Time::currentTimeMillis() ^ 0x5bd1e995ull, nullptr, useHint ? &hint : nullptr);
    const float mut = pMutation->load() * 0.01f;

    // irregular layout: uneven gaps between the six directions, and when each one is ready
    constexpr int kMain = kFirstMain;
    std::array<float, kMain> dirs {}, due {};
    { float gaps[kMain], sum = 0; for (auto& g : gaps) { g = 0.6f + 0.9f * rnd.nextFloat(); sum += g; }
      float a = rnd.nextFloat() * 6.2831853f; for (int i = 0; i < kMain; ++i) { a += gaps[i] / sum * 6.2831853f; dirs[(size_t) i] = a; } }
    for (auto& d : due) d = 0.12f + 0.8f * rnd.nextFloat();
    std::sort (due.begin(), due.end()); due[kMain - 1] = 1.0f;
    const int total = kFirstMin + rnd.nextInt (kFirstMax - kFirstMin + 1);     // 16..24 sounds
    std::array<int, kMain> kids {}; kids.fill (1);
    for (int k = kMain; k < total - kMain;)             // 1..6 variations each
        if (auto& c = kids[(size_t) rnd.nextInt (kMain)]; c < 6) { ++c; ++k; }
    std::array<bool, poly::Search::kIslands> used {};

    // finished sounds wait in a queue and come out in bursts of uneven size and timing (1, then 3, then 6, then 2 ...)
    struct Ready { Node nd; int parentKey; };            // parentKey: index in `made` of its parent, -1 = the seed
    std::vector<Ready> queue;
    std::vector<int> made;                               // id of every published sound, by key (0 = not yet / gone)
    int published = 0, keys = 0;
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    auto now = [&] { return (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0; };
    auto pickBurst = [&] { static const int sizes[] = { 1, 2, 2, 3, 3, 4, 5, 6 }; return sizes[rnd.nextInt (8)]; };
    int burst = 1;                                       // the very first sound comes alone
    double nextAt = 0.0;
    std::vector<std::pair<int, int>> keyOfQueue;         // (queue position -> key)
    auto release = [&] (bool finishing) -> bool
    {
        if (queue.empty() || now() < nextAt) return true;
        if ((int) queue.size() < burst && ! finishing) return true;
        const int nOut = std::min (burst, (int) queue.size());
        {
            const juce::ScopedLock sl (lock);
            if (ep != epoch) return false;
            for (int k = 0; k < nOut; ++k)
            {
                Ready rd = queue.front(); queue.erase (queue.begin());
                const int key = keyOfQueue.front().second; keyOfQueue.erase (keyOfQueue.begin());
                rd.nd.parent = rd.parentKey < 0 ? 0 : made[(size_t) rd.parentKey];
                if (rd.parentKey >= 0 && (rd.nd.parent == 0 || findLocked (rd.nd.parent) == nullptr)) continue;   // its parent was deleted meanwhile
                rd.nd.id = nextId++;
                made[(size_t) key] = rd.nd.id;
                nodes.push_back (rd.nd);
                ++published;
            }
            pruneLocked();
            growProgress.store (std::min (0.99f, (float) published / (float) total));
        }
        bump();
        burst = pickBurst();
        nextAt = now() + 0.5 + 1.4 * rnd.nextFloat();
        return true;
    };
    auto enqueue = [&] (const Node& nd, int parentKey) { const int key = keys++; made.push_back (0); queue.push_back ({ nd, parentKey }); keyOfQueue.push_back ({ (int) queue.size() - 1, key }); return key; };

    const double budget = kAlembicSeconds;
    int frozen = 0;
    for (int r = 0; frozen < kMain; ++r)
    {
        if (t.threadShouldExit()) return;
        { const juce::ScopedLock sl (lock); if (ep != epoch) return; }
        search.round();
        if (! release (false)) return;
        while (frozen < kMain && (now() >= due[(size_t) frozen] * budget || r >= 90) && r >= 2 + frozen)
        {
            int bi = -1;
            for (int i = 0; i < poly::Search::kIslands; ++i)
                if (! used[(size_t) i] && (bi < 0 || search.island (i).d < search.island (bi).d)) bi = i;
            used[(size_t) bi] = true;
            for (float step : { 0.08f, 0.03f }) search.polishOne (bi, step);
            search.setDone (bi);
            Node nd; nd.gen = 1; nd.geno = true; nd.patch = search.island (bi).best;
            nd.match = poly::Evaluator::matchPercent (search.island (bi).d);
            nd.angle = dirs[(size_t) frozen];
            nd.length = std::clamp (0.5f * (0.5f + 0.5f * (1.0f - nd.match / 100.0f)) + 0.5f * (0.35f + 0.65f * rnd.nextFloat()), 0.38f, 1.0f);   // closer to the sample = a little shorter
            const int mainKey = enqueue (nd, -1);
            // its variations, fanned out with room between them (the angle is the direction of the change, as when you drag a branch out)
            const int nk = kids[(size_t) frozen];
            const float gap = (nk > 4 ? 0.45f : 0.55f) + 0.2f * rnd.nextFloat();
            for (int c = 0; c < nk; ++c)
            {
                const float ang = nd.angle + ((float) c - 0.5f * (float) (nk - 1)) * gap + (rnd.nextFloat() - 0.5f) * 0.2f;
                const float len = std::clamp (0.12f + 0.85f * mut, 0.08f, 1.0f) * (0.75f + 0.5f * rnd.nextFloat());
                std::vector<poly::Patch> tries;
                for (int k = 0; k < 3; ++k) tries.push_back (poly::mutate (nd.patch, (uint32_t) rnd.nextInt(), ang + (rnd.nextFloat() - 0.5f) * 0.2f, len));
                const auto dist = search.distances (tries);
                const size_t closest = (size_t) (std::min_element (dist.begin(), dist.end()) - dist.begin());
                const poly::Patch best = tries[closest]; const float bd = dist[closest];
                Node kid; kid.gen = 2; kid.patch = best; kid.match = poly::Evaluator::matchPercent (bd);
                kid.angle = ang; kid.length = shownLength (len, soundDifference (nd.patch, best));
                enqueue (kid, mainKey);
            }
            ++frozen;
            if (! release (false)) return;
        }
    }
    // the rest, still in bursts
    while (! queue.empty())
    {
        if (t.threadShouldExit()) return;
        { const juce::ScopedLock sl (lock); if (ep != epoch) return; }
        if (! release (true)) return;
        t.wait (25);
    }
    // nothing picked while it grew: the closest match becomes the selected sound
    const juce::ScopedLock sl (lock);
    if (ep != epoch || selected != 0) return;
    int best = -1; float bm = -1.0f;
    for (auto& nd : nodes) if (nd.geno && nd.parent == 0 && nd.match > bm) { bm = nd.match; best = nd.id; }
    if (best > 0) { selected = best; applySelectionLocked(); auditionReq.store (2); }
}

void PolymerAudioProcessor::runAlembic (juce::Thread& t, int ep, int fromId)
{
    if (fromId == 0) { growFirst (t, ep); return; }
    poly::Audio src;
    poly::Patch start;
    float parentAngle = 0.0f; int parentGen = 0;
    {
        const juce::ScopedLock sl (lock);
        if (ep != epoch || source == nullptr) return;
        src = source->audio;
        if (fromId > 0) { const Node* nd = findLocked (fromId); if (nd == nullptr) return; start = nd->patch; parentAngle = nd->angle; parentGen = nd->gen; }
    }
    const poly::Target target = poly::makeTarget (src);
    if (! target.valid()) return;

    // a new plant: the network's guess gives three islands a head start
    poly::Patch hint;
    const bool useHint = fromId == 0 && net.ready();
    if (useHint) hint = net.guess (target);
    poly::Search search (target, (uint64_t) juce::Time::currentTimeMillis() ^ 0x5bd1e995ull, fromId > 0 ? &start : nullptr, useHint ? &hint : nullptr);
    std::array<int, poly::Search::kIslands> ids {};
    const float turn = fromId > 0 ? parentAngle - 1.25f : juce::Random::getSystemRandom().nextFloat() * 6.2831853f;
    const float spreadA = fromId > 0 ? 2.5f / (float) (poly::Search::kIslands - 1) : 6.2831853f / (float) poly::Search::kIslands;

    auto publish = [&] (bool first)
    {
        const juce::ScopedLock sl (lock);
        if (ep != epoch) return false;
        for (int i = 0; i < poly::Search::kIslands; ++i)
        {
            const auto& isl = search.island (i);
            const float match = poly::Evaluator::matchPercent (isl.d);
            if (first)
            {
                Node nd; nd.id = nextId++; nd.parent = fromId; nd.gen = parentGen + 1; nd.geno = true;
                nd.angle = turn + (float) i * spreadA;
                nodes.push_back (nd);
                ids[(size_t) i] = nd.id;
            }
            if (Node* nd = findLocked (ids[(size_t) i]))
            {
                nd->patch = isl.best;
                nd->match = match;
                nd->length = 0.2f + 0.75f * match / 100.0f;     // a better match grows a longer branch
            }
        }
        if (first) pruneLocked();
        return true;
    };

    const double t0 = juce::Time::getMillisecondCounterHiRes();
    auto elapsed = [&] { return (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0; };
    constexpr int kMinRounds = 8, kMaxRounds = 80;
    const double budget = kAlembicSeconds * 0.85;               // the rest for polishing
    for (int r = 0; r < kMaxRounds; ++r)
    {
        if (t.threadShouldExit()) return;
        { const juce::ScopedLock sl (lock); if (ep != epoch) return; }
        if (r >= kMinRounds && elapsed() > budget) break;
        search.round();
        if (! publish (r == 0)) return;
        growProgress.store ((float) std::min (0.85, std::max (elapsed() / kAlembicSeconds, (double) (r + 1) / kMaxRounds * 0.85)));
        bump();
    }
    for (float step : { 0.1f, 0.05f, 0.02f })
    {
        if (t.threadShouldExit()) return;
        { const juce::ScopedLock sl (lock); if (ep != epoch) return; }
        search.polish (step);
        if (! publish (false)) return;
        growProgress.store (std::min (0.99f, growProgress.load() + 0.05f));
        bump();
    }
    // the best match becomes the selected sound
    const juce::ScopedLock sl (lock);
    if (ep != epoch) return;
    int best = -1; float bm = -1.0f;
    for (int id : ids) if (const Node* nd = findLocked (id); nd != nullptr && nd->match > bm) { bm = nd->match; best = id; }
    if (best > 0) { selected = best; applySelectionLocked(); auditionReq.store (2); }
}

//==============================================================================
// State
//==============================================================================
juce::AudioProcessorEditor* PolymerAudioProcessor::createEditor() { return new PolymerEditor (*this); }

void PolymerAudioProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto root = std::make_unique<juce::XmlElement> ("PolymerState");
    root->setAttribute ("version", 10);
    if (auto params = apvts.copyState().createXml()) root->addChildElement (params.release());

    const juce::ScopedLock sl (lock);
    if (exportDirPath.isNotEmpty()) root->setAttribute ("exportDir", exportDirPath);
    if (uiWidth.load() > 0) root->setAttribute ("uiWidth", uiWidth.load());
    if (source != nullptr)
    {
        auto* plant = root->createNewChildElement ("Plant");
        plant->setAttribute ("rate", source->audio.sr);
        plant->setAttribute ("selected", selected);
        juce::MemoryBlock block = sourceFlac;
        if (block.getSize() == 0) encodeFlac16 (source->audio, block);
        plant->setAttribute ("flac", block.toBase64Encoding());
        for (auto& nd : nodes)
            if (nd.id > 0)
            {
                auto* x = plant->createNewChildElement ("Branch");
                x->setAttribute ("id", nd.id);
                x->setAttribute ("parent", nd.parent);
                x->setAttribute ("gen", nd.gen);
                x->setAttribute ("angle", (double) nd.angle);
                x->setAttribute ("length", (double) nd.length);
                x->setAttribute ("match", (double) nd.match);
                x->setAttribute ("geno", nd.geno);
                x->setAttribute ("root", (double) nd.patch.root);
                x->setAttribute ("level", (double) nd.patch.level);
                x->setAttribute ("engine", nd.patch.rev);
                x->setAttribute ("genes", genesToString (nd.patch));
            }
    }
    copyXmlToBinary (*root, dest);
}

void PolymerAudioProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("PolymerState")) return;

    if (auto* params = xml->getChildByName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*params));
    { const juce::ScopedLock sl (lock); exportDirPath = xml->getStringAttribute ("exportDir"); }
    uiWidth.store (xml->getIntAttribute ("uiWidth", 0));

    // version 6 keeps a "Plant"; older projects kept a "Cloud" of sample variations: only their sample comes back
    auto* plant = xml->getChildByName ("Plant");
    if (plant == nullptr) plant = xml->getChildByName ("Cloud");
    if (plant == nullptr) return;

    juce::MemoryBlock block;
    if (! block.fromBase64Encoding (plant->getStringAttribute ("flac"))) return;
    poly::Audio a;
    if (! decodeFlac (block, a)) return;
    setSource (std::move (a), false, &block);

    {
        const juce::ScopedLock sl (lock);
        int maxId = 0;
        for (auto* x : plant->getChildWithTagNameIterator ("Branch"))
        {
            Node nd;
            nd.id = x->getIntAttribute ("id");
            nd.parent = x->getIntAttribute ("parent");
            if (nd.id <= 0 || ! genesFromString (x->getStringAttribute ("genes"), nd.patch)) continue;
            nd.gen = x->getIntAttribute ("gen", 1);
            nd.angle = (float) x->getDoubleAttribute ("angle");
            nd.length = (float) juce::jlimit (0.05, 1.0, x->getDoubleAttribute ("length", 0.5));
            nd.match = (float) x->getDoubleAttribute ("match", -1.0);
            nd.geno = x->getBoolAttribute ("geno");
            nd.patch.root = (float) x->getDoubleAttribute ("root");
            nd.patch.level = (float) juce::jlimit (0.01, 40.0, x->getDoubleAttribute ("level", 1.0));
            nd.patch.rev = juce::jlimit (1, poly::kVoiceRev, x->getIntAttribute ("engine", 1));      // sounds saved by v11 or older keep playing on the engine they were made with
            if (findLocked (nd.parent) == nullptr) nd.parent = 0;
            nodes.push_back (nd);
            maxId = std::max (maxId, nd.id);
        }
        nextId = maxId + 1;
        selected = plant->getIntAttribute ("selected", 0);
        applySelectionLocked();
    }
    bump();
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PolymerAudioProcessor(); }
