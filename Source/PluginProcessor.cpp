#include "PluginProcessor.h"
#include "PluginEditor.h"

ARExciterAudioProcessor::ARExciterAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    inputGainAtom  = apvts.getRawParameterValue ("inputGain");
    outputGainAtom = apvts.getRawParameterValue ("outputGain");
    mixAtom        = apvts.getRawParameterValue ("mix");

    for (int i = 0; i < ar_exciter::kNumBands; ++i)
    {
        auto& atoms = bandAtoms[static_cast<size_t> (i)];
        atoms.freq     = apvts.getRawParameterValue (bandParamId (i, "freq"));
        atoms.q        = apvts.getRawParameterValue (bandParamId (i, "q"));
        atoms.drive    = apvts.getRawParameterValue (bandParamId (i, "drive"));
        atoms.mode     = apvts.getRawParameterValue (bandParamId (i, "mode"));
        atoms.routing  = apvts.getRawParameterValue (bandParamId (i, "routing"));
        atoms.enabled  = apvts.getRawParameterValue (bandParamId (i, "enabled"));
        atoms.solo     = apvts.getRawParameterValue (bandParamId (i, "solo"));
        atoms.soloPlus = apvts.getRawParameterValue (bandParamId (i, "soloPlus"));
    }
}

juce::String ARExciterAudioProcessor::bandParamId (int bandIndexZeroBased, const char* suffix)
{
    return "band" + juce::String (bandIndexZeroBased + 1) + "_" + juce::String (suffix);
}

juce::AudioProcessorValueTreeState::ParameterLayout ARExciterAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "inputGain", 1 },
        "Input Gain",
        juce::NormalisableRange<float> (-18.0f, 18.0f, 0.05f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "outputGain", 1 },
        "Output Gain",
        juce::NormalisableRange<float> (-18.0f, 18.0f, 0.05f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "mix", 1 },
        "Mix",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f),
        100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    const auto& modeNames = ar_exciter::getSaturationModeNames();
    const auto& routingNames = ar_exciter::getChannelRoutingNames();

    for (int i = 0; i < ar_exciter::kNumBands; ++i)
    {
        const auto& meta = ar_exciter::kDefaultBandMetadata[static_cast<size_t> (i)];
        const juce::String prefix = "Band " + juce::String (i + 1) + " (" + juce::String (meta.shortName) + ") ";
        juce::NormalisableRange<float> freqRange (ar_exciter::kMinFreqHz, ar_exciter::kMaxFreqHz, 0.1f);
        freqRange.setSkewForCentre (500.0f);

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { bandParamId (i, "freq"), 1 },
            prefix + "Frequency",
            freqRange,
            meta.defaultFreq,
            juce::AudioParameterFloatAttributes().withLabel ("Hz")));

        juce::NormalisableRange<float> qRange (ar_exciter::kMinQ, ar_exciter::kMaxQ, 0.01f);
        qRange.setSkewForCentre (1.2f);

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { bandParamId (i, "q"), 1 },
            prefix + "Q",
            qRange,
            meta.defaultQ));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { bandParamId (i, "drive"), 1 },
            prefix + "Drive",
            juce::NormalisableRange<float> (ar_exciter::kMinDriveDb, ar_exciter::kMaxDriveDb, 0.05f),
            meta.defaultDrive,
            juce::AudioParameterFloatAttributes().withLabel ("dB")));

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { bandParamId (i, "mode"), 1 },
            prefix + "Algorithm",
            modeNames,
            static_cast<int> (meta.defaultMode)));

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { bandParamId (i, "routing"), 1 },
            prefix + "Routing",
            routingNames,
            static_cast<int> (meta.defaultRouting)));

        params.push_back (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { bandParamId (i, "enabled"), 1 },
            prefix + "Active",
            true));

        params.push_back (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { bandParamId (i, "solo"), 1 },
            prefix + "Solo",
            false));

        params.push_back (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { bandParamId (i, "soloPlus"), 1 },
            prefix + "Solo+",
            false));
    }

    return { params.begin(), params.end() };
}

const juce::String ARExciterAudioProcessor::getName() const { return JucePlugin_Name; }
bool ARExciterAudioProcessor::acceptsMidi() const { return false; }
bool ARExciterAudioProcessor::producesMidi() const { return false; }
bool ARExciterAudioProcessor::isMidiEffect() const { return false; }
double ARExciterAudioProcessor::getTailLengthSeconds() const { return 0.0; }
int ARExciterAudioProcessor::getNumPrograms() { return 1; }
int ARExciterAudioProcessor::getCurrentProgram() { return 0; }
void ARExciterAudioProcessor::setCurrentProgram (int) {}
const juce::String ARExciterAudioProcessor::getProgramName (int) { return {}; }
void ARExciterAudioProcessor::changeProgramName (int, const juce::String&) {}

void ARExciterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    dsp.prepare (sampleRate, samplesPerBlock);
    setLatencySamples (dsp.getLatencySamples());
}

void ARExciterAudioProcessor::releaseResources()
{
    dsp.reset();
}

bool ARExciterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    return layouts.getMainInputChannelSet() == mainOut;
}

void ARExciterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const int totalNumInputChannels  = getTotalNumInputChannels();
    const int totalNumOutputChannels = getTotalNumOutputChannels();

    for (int i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear (i, 0, buffer.getNumSamples());

    std::array<ar_exciter::BandParams, ar_exciter::kNumBands> paramsSnapshot;
    for (int i = 0; i < ar_exciter::kNumBands; ++i)
    {
        const auto& a = bandAtoms[static_cast<size_t> (i)];
        auto& p = paramsSnapshot[static_cast<size_t> (i)];

        p.freq     = a.freq->load (std::memory_order_relaxed);
        p.q        = a.q->load (std::memory_order_relaxed);
        p.drive    = a.drive->load (std::memory_order_relaxed);
        p.mode     = static_cast<ar_exciter::SaturationMode> (static_cast<int> (std::lround (a.mode->load (std::memory_order_relaxed))));
        p.routing  = static_cast<ar_exciter::ChannelRouting> (static_cast<int> (std::lround (a.routing->load (std::memory_order_relaxed))));
        p.enabled  = a.enabled->load (std::memory_order_relaxed) >= 0.5f;
        p.solo     = a.solo->load (std::memory_order_relaxed) >= 0.5f;
        p.soloPlus = a.soloPlus->load (std::memory_order_relaxed) >= 0.5f;
    }

    const float inGainDb  = inputGainAtom->load (std::memory_order_relaxed);
    const float outGainDb = outputGainAtom->load (std::memory_order_relaxed);
    const float mixPct    = mixAtom->load (std::memory_order_relaxed);

    dsp.process (buffer, paramsSnapshot, inGainDb, outGainDb, mixPct);
}

bool ARExciterAudioProcessor::hasEditor() const { return true; }

juce::AudioProcessorEditor* ARExciterAudioProcessor::createEditor()
{
    return new ARExciterAudioProcessorEditor (*this);
}

void ARExciterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("uiSelectedBand", uiSelectedBand.load (std::memory_order_relaxed), nullptr);
    state.setProperty ("uiSpectrumView", uiSpectrumView.load (std::memory_order_relaxed), nullptr);
    state.setProperty ("uiEditorWidth",  uiEditorWidth.load (std::memory_order_relaxed), nullptr);
    state.setProperty ("uiEditorHeight", uiEditorHeight.load (std::memory_order_relaxed), nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void ARExciterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xmlState = getXmlFromBinary (data, sizeInBytes))
    {
        if (xmlState->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xmlState);
            uiSelectedBand.store (static_cast<int> (tree.getProperty ("uiSelectedBand", 1)), std::memory_order_relaxed);
            uiSpectrumView.store (static_cast<int> (tree.getProperty ("uiSpectrumView", 1)), std::memory_order_relaxed);
            uiEditorWidth.store  (static_cast<int> (tree.getProperty ("uiEditorWidth",  880)), std::memory_order_relaxed);
            uiEditorHeight.store (static_cast<int> (tree.getProperty ("uiEditorHeight", 560)), std::memory_order_relaxed);
            apvts.replaceState (tree);
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ARExciterAudioProcessor();
}
