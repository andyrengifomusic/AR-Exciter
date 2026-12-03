#pragma once

#include <JuceHeader.h>
#include "DSP/ExciterDSP.h"
#include <array>
#include <atomic>

class ARExciterAudioProcessor : public juce::AudioProcessor
{
public:
    ARExciterAudioProcessor();
    ~ARExciterAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    ar_exciter::ExciterDSP& getDSP() noexcept { return dsp; }
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }

    static juce::String bandParamId (int bandIndexZeroBased, const char* suffix);

    // Persisted UI state (not exposed to DAW automation)
    std::atomic<int> uiSelectedBand { 1 };
    std::atomic<int> uiSpectrumView { 1 }; // 0 = IN, 1 = OUT
    std::atomic<int> uiEditorWidth  { 880 };
    std::atomic<int> uiEditorHeight { 560 };

static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    struct CachedBandAtoms
    {
        std::atomic<float>* freq = nullptr;
        std::atomic<float>* q = nullptr;
        std::atomic<float>* drive = nullptr;
        std::atomic<float>* mode = nullptr;
        std::atomic<float>* routing = nullptr;
        std::atomic<float>* enabled = nullptr;
        std::atomic<float>* solo = nullptr;
        std::atomic<float>* soloPlus = nullptr;
    };

    juce::AudioProcessorValueTreeState apvts;
    ar_exciter::ExciterDSP dsp;
    std::atomic<double> currentSampleRate { 48000.0 };

    std::atomic<float>* inputGainAtom = nullptr;
    std::atomic<float>* outputGainAtom = nullptr;
    std::atomic<float>* mixAtom = nullptr;
    std::array<CachedBandAtoms, ar_exciter::kNumBands> bandAtoms {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ARExciterAudioProcessor)
};
