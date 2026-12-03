#pragma once

#include <JuceHeader.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace ar_exciter
{

inline constexpr int kNumBands = 7;
inline constexpr float kMinFreqHz = 10.0f;
inline constexpr float kMaxFreqHz = 20000.0f;
inline constexpr float kMinDriveDb = 0.0f;
inline constexpr float kMaxDriveDb = 24.0f;
inline constexpr float kMinQ = 0.2f;
inline constexpr float kMaxQ = 6.0f;

enum class SaturationMode : int
{
    Tube = 0,
    WarmTube,
    Tape,
    ClassA,
    Diode,
    SolidState,
    Digital,
    Clean,
    Count
};

enum class ChannelRouting : int
{
    Stereo = 0,
    Mid,
    Side,
    Count
};

struct BandMetadata
{
    int id;
    const char* name;
    const char* shortName;
    float defaultFreq;
    float defaultQ;
    float defaultDrive;
    SaturationMode defaultMode;
    ChannelRouting defaultRouting;
    juce::uint32 colorArgb;
};

inline constexpr std::array<BandMetadata, kNumBands> kDefaultBandMetadata {{
    { 1, "Sub / Bass",   "Sub",   65.0f,    1.15f, 0.0f, SaturationMode::WarmTube,   ChannelRouting::Mid,    0xfff59e0b },
    { 2, "Low Mid",      "Low",   180.0f,   1.35f, 0.0f, SaturationMode::Tape,       ChannelRouting::Stereo, 0xff10b981 },
    { 3, "Low-Mid Body", "LoMid", 460.0f,   1.45f, 0.0f, SaturationMode::Tape,       ChannelRouting::Stereo, 0xff14b8a6 },
    { 4, "Mid",          "Mid",   1150.0f,  1.50f, 0.0f, SaturationMode::ClassA,     ChannelRouting::Stereo, 0xff06b6d4 },
    { 5, "Presence",     "Pres",  2700.0f,  1.55f, 0.0f, SaturationMode::Tube,       ChannelRouting::Stereo, 0xff3b82f6 },
    { 6, "High Mid",     "HiMid", 6000.0f,  1.45f, 0.0f, SaturationMode::Tube,       ChannelRouting::Stereo, 0xff8b5cf6 },
    { 7, "Air / Treble", "Air",   12800.0f, 1.15f, 0.0f, SaturationMode::SolidState, ChannelRouting::Side,   0xffec4899 }
}};

inline const juce::StringArray& getSaturationModeNames()
{
    static const juce::StringArray names {
        "Tube", "Warm Tube", "Tape", "Class A", "Diode", "Solid State", "Digital", "Clean"
    };
    return names;
}

inline const juce::StringArray& getChannelRoutingNames()
{
    static const juce::StringArray names { "Stereo", "Mid", "Side" };
    return names;
}

struct BandParams
{
    float freq = 1000.0f;
    float q = 1.4f;
    float drive = 0.0f;
    SaturationMode mode = SaturationMode::Tube;
    ChannelRouting routing = ChannelRouting::Stereo;
    bool enabled = true;
    bool solo = false;
    bool soloPlus = false;
};

class SpectrumFifo
{
public:
    static constexpr int kCapacity = 16384;

    SpectrumFifo()
    {
        buffer.assign (kCapacity, 0.0f);
    }

    void reset() noexcept
    {
        fifo.reset();
        std::fill (buffer.begin(), buffer.end(), 0.0f);
    }

    void pushStereoAsMono (const float* left, const float* right, int numSamples) noexcept
    {
        if (numSamples <= 0 || left == nullptr)
            return;

        const auto scope = fifo.write (numSamples);

        for (int i = 0; i < scope.blockSize1; ++i)
        {
            const float l = left[i];
            const float r = (right != nullptr) ? right[i] : l;
            buffer[static_cast<size_t> (scope.startIndex1 + i)] = 0.5f * (l + r);
        }

        for (int i = 0; i < scope.blockSize2; ++i)
        {
            const int srcIdx = scope.blockSize1 + i;
            const float l = left[srcIdx];
            const float r = (right != nullptr) ? right[srcIdx] : l;
            buffer[static_cast<size_t> (scope.startIndex2 + i)] = 0.5f * (l + r);
        }
    }

    int pullAvailable (float* dest, int maxSamples) noexcept
    {
        const int ready = fifo.getNumReady();
        const int toRead = std::min (ready, maxSamples);
        if (toRead <= 0)
            return 0;

        const auto scope = fifo.read (toRead);

        if (scope.blockSize1 > 0)
            std::copy_n (buffer.data() + scope.startIndex1, scope.blockSize1, dest);

        if (scope.blockSize2 > 0)
            std::copy_n (buffer.data() + scope.startIndex2, scope.blockSize2, dest + scope.blockSize1);

        return scope.blockSize1 + scope.blockSize2;
    }

private:
    juce::AbstractFifo fifo { kCapacity };
    std::vector<float> buffer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrumFifo)
};

class BiquadBPF64
{
public:
    void reset() noexcept
    {
        x1L = x2L = y1L = y2L = 0.0;
        x1R = x2R = y1R = y2R = 0.0;
    }

    void update (double freq, double q, double sampleRate) noexcept
    {
        const double f0 = std::clamp (freq, 10.0, sampleRate * 0.48);
        const double safeQ = std::max (0.1, q);
        const double w0 = (2.0 * juce::MathConstants<double>::pi * f0) / sampleRate;
        const double sinW = std::sin (w0);
        const double cosW = std::cos (w0);
        const double alpha = sinW / (2.0 * safeQ);
        const double a0 = 1.0 + alpha;

        b0 = alpha / a0;
        b1 = 0.0;
        b2 = -alpha / a0;
        a1 = (-2.0 * cosW) / a0;
        a2 = (1.0 - alpha) / a0;
    }

    inline void processStereo (double xL, double xR, double& outL, double& outR) noexcept
    {
        const double yL = b0 * xL + b1 * x1L + b2 * x2L - a1 * y1L - a2 * y2L;
        x2L = x1L;
        x1L = xL;
        y2L = y1L;
        y1L = yL;

        const double yR = b0 * xR + b1 * x1R + b2 * x2R - a1 * y1R - a2 * y2R;
        x2R = x1R;
        x1R = xR;
        y2R = y1R;
        y1R = yR;

        outL = yL;
        outR = yR;
    }

    inline double processMonoL (double x) noexcept
    {
        const double yL = b0 * x + b1 * x1L + b2 * x2L - a1 * y1L - a2 * y2L;
        x2L = x1L;
        x1L = x;
        y2L = y1L;
        y1L = yL;
        return yL;
    }

private:
    double b0 = 0.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double x1L = 0.0, x2L = 0.0, y1L = 0.0, y2L = 0.0;
    double x1R = 0.0, x2R = 0.0, y1R = 0.0, y2R = 0.0;
};

class DCBlocker64
{
public:
    void prepare (double sampleRate) noexcept
    {
        const double fc = 10.0;
        const double w = 2.0 * juce::MathConstants<double>::pi * fc / std::max (1000.0, sampleRate);
        r = std::clamp (1.0 - w, 0.9, 0.9999);
        reset();
    }

    void reset() noexcept
    {
        x1L = y1L = 0.0;
        x1R = y1R = 0.0;
    }

    inline void processStereo (double& l, double& rCh) noexcept
    {
        const double outL = l - x1L + r * y1L;
        x1L = l;
        y1L = outL;
        l = outL;

        const double outR = rCh - x1R + r * y1R;
        x1R = rCh;
        y1R = outR;
        rCh = outR;
    }

private:
    double r = 0.999;
    double x1L = 0.0, y1L = 0.0;
    double x1R = 0.0, y1R = 0.0;
};

class ExciterDSP
{
public:
    ExciterDSP() = default;

    void prepare (double sampleRate, int samplesPerBlock)
    {
        baseSampleRate = std::max (8000.0, sampleRate);
        maxBlockSize = std::max (64, samplesPerBlock);

        // 4x Oversampling (factor exponent 2), linear-phase equiripple FIR
        oversampling = std::make_unique<juce::dsp::Oversampling<double>> (
            2, 2, juce::dsp::Oversampling<double>::filterHalfBandFIREquiripple, true);
        oversampling->initProcessing (static_cast<size_t> (maxBlockSize));

        oversampledRate = baseSampleRate * static_cast<double> (oversampling->getOversamplingFactor());
        doubleBuffer.setSize (2, maxBlockSize, false, true, true);

        inGainSmooth.reset (oversampledRate, 0.015);
        outGainSmooth.reset (oversampledRate, 0.015);
        mixSmooth.reset (oversampledRate, 0.015);

        for (int b = 0; b < kNumBands; ++b)
        {
            const auto& meta = kDefaultBandMetadata[static_cast<size_t> (b)];
            auto& state = bandStates[static_cast<size_t> (b)];

            state.freqSmooth.reset (oversampledRate, 0.020);
            state.qSmooth.reset (oversampledRate, 0.020);
            state.driveSmooth.reset (oversampledRate, 0.015);
            state.enableSmooth.reset (oversampledRate, 0.005);

            state.freqSmooth.setCurrentAndTargetValue (meta.defaultFreq);
            state.qSmooth.setCurrentAndTargetValue (meta.defaultQ);
            state.driveSmooth.setCurrentAndTargetValue (meta.defaultDrive);
            state.enableSmooth.setCurrentAndTargetValue (1.0);

            state.filter.reset();
            state.filter.update (meta.defaultFreq, meta.defaultQ, oversampledRate);
        }

        harmonicDcBlocker.prepare (oversampledRate);
        inFifo.reset();
        outFifo.reset();
    }

    void reset() noexcept
    {
        if (oversampling != nullptr)
            oversampling->reset();

        for (auto& state : bandStates)
            state.filter.reset();

        harmonicDcBlocker.reset();
        inFifo.reset();
        outFifo.reset();
    }

    int getLatencySamples() const noexcept
    {
        if (oversampling == nullptr)
            return 0;

        return static_cast<int> (std::lround (oversampling->getLatencyInSamples()));
    }

    SpectrumFifo& getInFifo() noexcept { return inFifo; }
    SpectrumFifo& getOutFifo() noexcept { return outFifo; }

    void process (juce::AudioBuffer<float>& buffer,
                  const std::array<BandParams, kNumBands>& params,
                  float inputGainDb,
                  float outputGainDb,
                  float mixPct) noexcept
    {
        juce::ScopedNoDenormals noDenormals;

        const int numChannels = buffer.getNumChannels();
        const int totalSamples = buffer.getNumSamples();

        if (numChannels <= 0 || totalSamples <= 0 || oversampling == nullptr)
            return;

        // Feed pre-processing spectrum analyzer (raw input)
        const float* inReadL = buffer.getReadPointer (0);
        const float* inReadR = (numChannels > 1) ? buffer.getReadPointer (1) : nullptr;
        inFifo.pushStereoAsMono (inReadL, inReadR, totalSamples);

        const double targetInLin = juce::Decibels::decibelsToGain (static_cast<double> (inputGainDb), -100.0);
        const double targetOutLin = juce::Decibels::decibelsToGain (static_cast<double> (outputGainDb), -100.0);
        const double targetMixFrac = std::clamp (static_cast<double> (mixPct) / 100.0, 0.0, 1.0);

        inGainSmooth.setTargetValue (targetInLin);
        outGainSmooth.setTargetValue (targetOutLin);
        mixSmooth.setTargetValue (targetMixFrac);

        const bool anySolo = std::any_of (params.begin(), params.end(), [] (const BandParams& b) { return b.solo; });
        const bool anySoloPlus = std::any_of (params.begin(), params.end(), [] (const BandParams& b) { return b.soloPlus; });

        for (int b = 0; b < kNumBands; ++b)
        {
            const auto& p = params[static_cast<size_t> (b)];
            auto& state = bandStates[static_cast<size_t> (b)];

            state.freqSmooth.setTargetValue (std::clamp (static_cast<double> (p.freq), 10.0, 20000.0));
            state.qSmooth.setTargetValue (std::clamp (static_cast<double> (p.q), 0.2, 6.0));
            state.driveSmooth.setTargetValue (std::clamp (static_cast<double> (p.drive), 0.0, 24.0));

            bool active = p.enabled;
            if (anySolo)
                active = p.solo;
            else if (anySoloPlus)
                active = p.enabled && p.soloPlus;

            state.enableSmooth.setTargetValue (active ? 1.0 : 0.0);
        }

        // Process in chunks bounded by maxBlockSize to remain allocation-free
        int offset = 0;
        while (offset < totalSamples)
        {
            const int chunk = std::min (maxBlockSize, totalSamples - offset);

            float* bufL = buffer.getWritePointer (0) + offset;
            float* bufR = (numChannels > 1) ? (buffer.getWritePointer (1) + offset) : nullptr;

            double* dblL = doubleBuffer.getWritePointer (0);
            double* dblR = doubleBuffer.getWritePointer (1);

            for (int i = 0; i < chunk; ++i)
            {
                const double sL = static_cast<double> (bufL[i]);
                const double sR = (bufR != nullptr) ? static_cast<double> (bufR[i]) : sL;
                dblL[i] = sL;
                dblR[i] = sR;
            }

            juce::dsp::AudioBlock<double> baseBlock (doubleBuffer.getArrayOfWritePointers(),
                                                     2,
                                                     static_cast<size_t> (chunk));
            auto osBlock = oversampling->processSamplesUp (baseBlock);

            const size_t osSamples = osBlock.getNumSamples();
            double* osL = osBlock.getChannelPointer (0);
            double* osR = osBlock.getChannelPointer (1);

            static constexpr double kInvSqrt2 = 0.70710678118654752440;

            for (size_t i = 0; i < osSamples; ++i)
            {
                const double inLin = inGainSmooth.getNextValue();
                const double outLin = outGainSmooth.getNextValue();
                const double wetFrac = mixSmooth.getNextValue();
                const double dryFrac = 1.0 - wetFrac;

                const double rawL = osL[i] * inLin;
                const double rawR = osR[i] * inLin;

                const double midIn = (rawL + rawR) * kInvSqrt2;
                const double sideIn = (rawL - rawR) * kInvSqrt2;

                double totalSatL = 0.0;
                double totalSatR = 0.0;
                double soloOutL = 0.0;
                double soloOutR = 0.0;

                for (int b = 0; b < kNumBands; ++b)
                {
                    const auto& p = params[static_cast<size_t> (b)];
                    auto& state = bandStates[static_cast<size_t> (b)];

                    const double freq = state.freqSmooth.getNextValue();
                    const double q = state.qSmooth.getNextValue();
                    const double driveDb = state.driveSmooth.getNextValue();
                    const double gate = state.enableSmooth.getNextValue();

                    if (state.freqSmooth.isSmoothing() || state.qSmooth.isSmoothing()
                        || std::abs (freq - state.lastFreq) > 1e-4
                        || std::abs (q - state.lastQ) > 1e-5)
                    {
                        state.filter.update (freq, q, oversampledRate);
                        state.lastFreq = freq;
                        state.lastQ = q;
                    }

                    if (p.routing == ChannelRouting::Mid)
                    {
                        const double bpfMid = state.filter.processMonoL (midIn);
                        if (gate <= 1e-6)
                            continue;

                        if (anySolo)
                        {
                            const double satMid = p.enabled ? saturate (bpfMid, driveDb, p.mode) : 0.0;
                            const double midOut = (bpfMid + satMid * wetFrac) * kInvSqrt2 * gate;
                            soloOutL += midOut;
                            soloOutR += midOut;
                        }
                        else
                        {
                            const double satMid = saturate (bpfMid, driveDb, p.mode) * gate;
                            totalSatL += satMid * kInvSqrt2;
                            totalSatR += satMid * kInvSqrt2;
                        }
                    }
                    else if (p.routing == ChannelRouting::Side)
                    {
                        const double bpfSide = state.filter.processMonoL (sideIn);
                        if (gate <= 1e-6)
                            continue;

                        if (anySolo)
                        {
                            const double satSide = p.enabled ? saturate (bpfSide, driveDb, p.mode) : 0.0;
                            const double sideOut = (bpfSide + satSide * wetFrac) * kInvSqrt2 * gate;
                            soloOutL += sideOut;
                            soloOutR -= sideOut;
                        }
                        else
                        {
                            const double satSide = saturate (bpfSide, driveDb, p.mode) * gate;
                            totalSatL += satSide * kInvSqrt2;
                            totalSatR -= satSide * kInvSqrt2;
                        }
                    }
                    else
                    {
                        double bpfL = 0.0;
                        double bpfR = 0.0;
                        state.filter.processStereo (rawL, rawR, bpfL, bpfR);

                        if (gate <= 1e-6)
                            continue;

                        if (anySolo)
                        {
                            const double satL = p.enabled ? saturate (bpfL, driveDb, p.mode) : 0.0;
                            const double satR = p.enabled ? saturate (bpfR, driveDb, p.mode) : 0.0;
                            soloOutL += (bpfL + satL * wetFrac) * gate;
                            soloOutR += (bpfR + satR * wetFrac) * gate;
                        }
                        else
                        {
                            totalSatL += saturate (bpfL, driveDb, p.mode) * gate;
                            totalSatR += saturate (bpfR, driveDb, p.mode) * gate;
                        }
                    }
                }

                if (anySolo)
                {
                    harmonicDcBlocker.processStereo (soloOutL, soloOutR);
                    osL[i] = soloOutL * outLin;
                    osR[i] = soloOutR * outLin;
                }
                else
                {
                    harmonicDcBlocker.processStereo (totalSatL, totalSatR);
                    osL[i] = (rawL * dryFrac + (rawL + totalSatL) * wetFrac) * outLin;
                    osR[i] = (rawR * dryFrac + (rawR + totalSatR) * wetFrac) * outLin;
                }
            }

            oversampling->processSamplesDown (baseBlock);

            for (int i = 0; i < chunk; ++i)
            {
                const float outL = static_cast<float> (dblL[i]);
                const float outR = static_cast<float> (dblR[i]);

                bufL[i] = outL;
                if (bufR != nullptr)
                    bufR[i] = outR;
            }

            offset += chunk;
        }

        // Feed post-processing spectrum analyzer (processed output)
        const float* outReadL = buffer.getReadPointer (0);
        const float* outReadR = (numChannels > 1) ? buffer.getReadPointer (1) : nullptr;
        outFifo.pushStereoAsMono (outReadL, outReadR, totalSamples);
    }

private:
    static inline double saturate (double x, double driveDb, SaturationMode mode) noexcept
    {
        if (driveDb <= 0.05)
            return 0.0;

        const double driveLin = std::pow (10.0, driveDb / 20.0);
        const double v = x * driveLin;

        double sat = 0.0;
        switch (mode)
        {
            case SaturationMode::Tube:
                sat = std::tanh (v + 0.15 * v * v) - 0.15 * std::tanh (v);
                break;

            case SaturationMode::WarmTube:
                sat = (1.5 * v) / std::sqrt (1.0 + v * v);
                break;

            case SaturationMode::Tape:
            {
                constexpr double kPi = juce::MathConstants<double>::pi;
                sat = std::tanh (1.2 * v) - 0.1 * std::sin (std::clamp (v * 1.5, -kPi, kPi));
                break;
            }

            case SaturationMode::ClassA:
                sat = (v > 0.0) ? std::tanh (v) : (std::tanh (v * 1.3) * 0.8);
                break;

            case SaturationMode::Diode:
                sat = std::clamp (v * 1.4, -0.8, 0.8);
                break;

            case SaturationMode::SolidState:
            {
                constexpr double kHalfPi = juce::MathConstants<double>::halfPi;
                sat = std::sin (std::clamp (v, -kHalfPi, kHalfPi));
                break;
            }

            case SaturationMode::Digital:
            {
                constexpr double kSteps = 16.0;
                sat = std::round (std::tanh (v) * kSteps) / kSteps;
                break;
            }

            case SaturationMode::Clean:
sat = v;
                break;
        }

        const double scale = 0.5 * (1.0 - std::exp (-driveDb / 12.0));
        return sat * scale;
    }

    struct BandState
    {
        BiquadBPF64 filter;
        juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> freqSmooth;
        juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> qSmooth;
        juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> driveSmooth;
        juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> enableSmooth;
        double lastFreq = -1.0;
        double lastQ = -1.0;
    };

    double baseSampleRate = 48000.0;
    double oversampledRate = 192000.0;
    int maxBlockSize = 512;

    std::unique_ptr<juce::dsp::Oversampling<double>> oversampling;
    juce::AudioBuffer<double> doubleBuffer;

    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> inGainSmooth;
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> outGainSmooth;
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear> mixSmooth;

    std::array<BandState, kNumBands> bandStates;
    DCBlocker64 harmonicDcBlocker;

    SpectrumFifo inFifo;
    SpectrumFifo outFifo;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExciterDSP)
};

} // namespace ar_exciter
