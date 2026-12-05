#pragma once

#include <JuceHeader.h>
#include "../PluginProcessor.h"
#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace ar_exciter
{

class SpectrumAnalyzerComponent : public juce::Component,
                                  private juce::Timer
{
public:
    static constexpr int kFftOrder = 13; // 2^13 = 8192 samples
    static constexpr int kFftSize  = 1 << kFftOrder;
    static constexpr float kMinDb  = -90.0f;
    static constexpr float kMaxDb  = 0.0f;

    explicit SpectrumAnalyzerComponent (ARExciterAudioProcessor& proc)
        : processor (proc),
          apvts (proc.getAPVTS()),
          forwardFFT (kFftOrder),
          hannWindow (kFftSize, juce::dsp::WindowingFunction<float>::hann, false)
    {
        inRingBuffer.assign (kFftSize, 0.0f);
        outRingBuffer.assign (kFftSize, 0.0f);
        tempPullBuffer.assign (SpectrumFifo::kCapacity, 0.0f);
        fftWorkspace.assign (kFftSize * 2, 0.0f);

        selectedBandId = std::clamp (processor.uiSelectedBand.load (std::memory_order_relaxed), 1, kNumBands);
        spectrumView = (processor.uiSpectrumView.load (std::memory_order_relaxed) == 0)
                           ? SpectrumView::In
                           : SpectrumView::Out;

        for (int i = 0; i < kNumBands; ++i)
        {
            const juce::String idxStr = juce::String (i);
            bandAtomPtrs[static_cast<size_t> (i)] = {
                apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (i, "freq")),
                apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (i, "q")),
                apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (i, "drive")),
                apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (i, "mode")),
                apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (i, "routing")),
                apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (i, "enabled"))
            };
        }

        addAndMakeVisible (inToggleBtn);
        addAndMakeVisible (outToggleBtn);

        inToggleBtn.setButtonText ("IN");
        outToggleBtn.setButtonText ("OUT");
        inToggleBtn.setMouseCursor (juce::MouseCursor::PointingHandCursor);
        outToggleBtn.setMouseCursor (juce::MouseCursor::PointingHandCursor);

        inToggleBtn.onClick = [this]
        {
            spectrumView = SpectrumView::In;
            processor.uiSpectrumView.store (0, std::memory_order_relaxed);
            updateToggleButtonStyles();
            repaint();
        };

        outToggleBtn.onClick = [this]
        {
            spectrumView = SpectrumView::Out;
            processor.uiSpectrumView.store (1, std::memory_order_relaxed);
            updateToggleButtonStyles();
            repaint();
        };

        for (int i = 0; i < kNumBands; ++i)
        {
            auto* chip = bandChips.add (new BandChipButton (i + 1));
            chip->setMouseCursor (juce::MouseCursor::PointingHandCursor);
            chip->setTooltip (kDefaultBandMetadata[static_cast<size_t> (i)].name);
            chip->onClick = [this, id = i + 1]
            {
                setSelectedBandId (id);
            };
            addAndMakeVisible (chip);
        }

        updateToggleButtonStyles();
        refreshBandSnapshots();
        startTimerHz (60);
    }

    ~SpectrumAnalyzerComponent() override
    {
        stopTimer();
    }

    std::function<void (int)> onBandSelected;

    void setSelectedBandId (int bandId)
    {
        const int clamped = std::clamp (bandId, 1, kNumBands);
        if (selectedBandId != clamped)
        {
            selectedBandId = clamped;
            processor.uiSelectedBand.store (clamped, std::memory_order_relaxed);
            if (onBandSelected)
                onBandSelected (clamped);
            repaint();
        }
    }

    int getSelectedBandId() const noexcept { return selectedBandId; }

    void resized() override
    {
        auto area = getLocalBounds().reduced (12, 10);

        // Header row with IN / OUT switch on top-right
        auto headerRow = area.removeFromTop (22);
        auto toggleBox = headerRow.removeFromRight (74).withHeight (20);
        inToggleBtn.setBounds (toggleBox.removeFromLeft (36).reduced (1));
        outToggleBtn.setBounds (toggleBox.reduced (1));

        // Bottom 7-band selector row
        area.removeFromBottom (2);
        auto chipsRow = area.removeFromBottom (28);
        const int gap = 4;
        const int totalGap = gap * (kNumBands - 1);
        const int chipW = std::max (20, (chipsRow.getWidth() - totalGap) / kNumBands);
        for (int i = 0; i < kNumBands; ++i)
        {
            const int x = chipsRow.getX() + i * (chipW + gap);
            const int w = (i == kNumBands - 1) ? (chipsRow.getRight() - x) : chipW;
            bandChips[i]->setBounds (x, chipsRow.getY() + 3, w, chipsRow.getHeight() - 3);
        }

        // Hz ruler strip aligned 1:1 with plot area (leaving 40px left dB ruler)
        area.removeFromTop (2);
        auto hzRow = area.removeFromTop (16);
        hzRulerBounds = hzRow.withTrimmedLeft (40);

        area.removeFromTop (4);
        area.removeFromBottom (4);

        dbRulerBounds = area.removeFromLeft (40);
        plotBounds = area;
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();

        // Panel dark background
        juce::ColourGradient bgGrad (juce::Colour (0xff0f1012), 0.0f, 0.0f,
                                     juce::Colour (0xff070809), 0.0f, bounds.getBottom(), false);
        g.setGradientFill (bgGrad);
        g.fillRoundedRectangle (bounds, 8.0f);

        g.setColour (juce::Colour (0xcc27272a));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f, 1.0f);

        // Toggle container background
        if (inToggleBtn.getBounds().getWidth() > 0)
        {
            auto switchBg = inToggleBtn.getBounds().getUnion (outToggleBtn.getBounds()).expanded (2).toFloat();
            g.setColour (juce::Colour (0xff09090b));
            g.fillRoundedRectangle (switchBg, 4.0f);
            g.setColour (juce::Colour (0xff27272a));
            g.drawRoundedRectangle (switchBg, 4.0f, 1.0f);
        }

        drawHzRuler (g);
        drawDbRuler (g);
        drawPlotArea (g);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! plotBounds.contains (e.getPosition()))
            return;

        const int hitBand = findHitBand (e.position);
        if (hitBand > 0)
        {
            setSelectedBandId (hitBand);
            draggingBandId = hitBand;

            if (auto* freqParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (hitBand - 1, "freq")))
                freqParam->beginChangeGesture();
            if (auto* driveParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (hitBand - 1, "drive")))
                driveParam->beginChangeGesture();

            applyPositionToBand (hitBand, e.position);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggingBandId > 0)
            applyPositionToBand (draggingBandId, e.position);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (draggingBandId > 0)
        {
            if (auto* freqParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (draggingBandId - 1, "freq")))
                freqParam->endChangeGesture();
            if (auto* driveParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (draggingBandId - 1, "drive")))
                driveParam->endChangeGesture();

            draggingBandId = -1;
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! plotBounds.contains (e.getPosition()))
            return;

        const int hitBand = findHitBand (e.position);
        if (hitBand > 0)
        {
            setSelectedBandId (hitBand);
            if (auto* driveParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (hitBand - 1, "drive")))
            {
                driveParam->beginChangeGesture();
                driveParam->setValueNotifyingHost (driveParam->convertTo0to1 (0.0f));
                driveParam->endChangeGesture();
            }
        }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (! plotBounds.contains (e.getPosition()) || std::abs (wheel.deltaY) < 1e-4f)
            return;

        const int hitBand = findHitBand (e.position);
        const int targetBand = (hitBand > 0) ? hitBand : selectedBandId;

        if (auto* qParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (targetBand - 1, "q")))
        {
            const float currentQ = bandSnapshots[static_cast<size_t> (targetBand - 1)].q;
            const float delta = wheel.deltaY * (e.mods.isShiftDown() ? 0.35f : 1.2f);
            const float nextQ = std::clamp (currentQ + delta, kMinQ, kMaxQ);

            qParam->beginChangeGesture();
            qParam->setValueNotifyingHost (qParam->convertTo0to1 (nextQ));
            qParam->endChangeGesture();
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (plotBounds.contains (e.getPosition()) && findHitBand (e.position) > 0)
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        else
            setMouseCursor (juce::MouseCursor::NormalCursor);
    }

enum class SpectrumView { In, Out };

    struct BandAtomPtrs
    {
        std::atomic<float>* freq = nullptr;
        std::atomic<float>* q = nullptr;
        std::atomic<float>* drive = nullptr;
        std::atomic<float>* mode = nullptr;
        std::atomic<float>* routing = nullptr;
        std::atomic<float>* enabled = nullptr;
    };

    struct BandSnapshot
    {
        float freq = 1000.0f;
        float q = 1.4f;
        float drive = 0.0f;
        int mode = 0;
        int routing = 0;
        bool enabled = true;
    };

    class ToggleSwitchButton : public juce::TextButton
    {
    public:
        void setActiveStyle (bool active, juce::Colour bg, juce::Colour fg, juce::Colour border)
        {
            isActive = active;
            activeBg = bg;
            activeFg = fg;
            activeBorder = border;
            repaint();
        }

        void paintButton (juce::Graphics& g, bool shouldDrawButtonAsHighlighted, bool) override
        {
            const auto r = getLocalBounds().toFloat();
            if (isActive)
            {
                g.setColour (activeBg);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (activeBorder);
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
                g.setColour (activeFg);
            }
            else
            {
                g.setColour (shouldDrawButtonAsHighlighted ? juce::Colour (0xffd4d4d8) : juce::Colour (0xff71717a));
            }

            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::bold)));
            g.drawText (getButtonText(), r, juce::Justification::centred, false);
        }

    private:
        bool isActive = false;
        juce::Colour activeBg { juce::Colours::transparentBlack };
        juce::Colour activeFg {};
        juce::Colour activeBorder {};
    };

    class BandChipButton : public juce::Button
    {
    public:
        explicit BandChipButton (int bandIdIn)
            : juce::Button ("BandChip_" + juce::String (bandIdIn)), bandId (bandIdIn)
        {
        }

        void updateState (bool selected, float freqHz, float driveDb, bool enabled)
        {
            if (isSelected != selected
                || std::abs (freq - freqHz) > 0.4f
                || std::abs (drive - driveDb) > 0.04f
                || isBandEnabled != enabled)
            {
                isSelected = selected;
                freq = freqHz;
                drive = driveDb;
                isBandEnabled = enabled;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool isHighlighted, bool) override
        {
            const auto& meta = kDefaultBandMetadata[static_cast<size_t> (bandId - 1)];
            const auto r = getLocalBounds().toFloat();

            if (isSelected)
                g.setColour (juce::Colour (0xe627272a));
            else if (isHighlighted)
                g.setColour (juce::Colour (0x8027272a));
            else
                g.setColour (juce::Colour (0x9918181b));

            g.fillRoundedRectangle (r, 4.0f);

            g.setColour (isSelected ? juce::Colour (0xff71717a) : juce::Colour (0xcc27272a));
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

            const float alpha = isBandEnabled ? 1.0f : 0.45f;
            const auto bandColor = juce::Colour (meta.colorArgb).withAlpha (alpha);

            // Color dot
            const float dotR = 3.0f;
            g.setColour (bandColor);
            g.fillEllipse (r.getX() + 6.0f, r.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);

            // Short name
            const auto labelFont = juce::Font (juce::FontOptions (10.5f, juce::Font::bold));
            g.setFont (labelFont);
            g.setColour (juce::Colour (0xffe4e4e7).withAlpha (alpha));
            g.drawText (meta.shortName,
                        juce::Rectangle<float> (r.getX() + 15.0f, r.getY(), 36.0f, r.getHeight()),
                        juce::Justification::centredLeft, true);

            // Drive + Freq readout on right
            const auto monoFont = juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.5f, juce::Font::plain));
            g.setFont (monoFont);

            const juce::String driveText = "+" + juce::String (drive, 1);
            const juce::String freqText = (freq >= 1000.0f)
                                              ? (juce::String (freq / 1000.0f, 1) + "k")
                                              : juce::String (juce::roundToInt (freq));

            const float rightPad = 5.0f;
            const float driveW = 28.0f;
            const float freqW = 28.0f;

            g.setColour (juce::Colour (0xffe4e4e7).withAlpha (alpha));
            g.drawText (driveText,
                        juce::Rectangle<float> (r.getRight() - rightPad - driveW, r.getY(), driveW, r.getHeight()),
                        juce::Justification::centredRight, false);

            if (r.getWidth() > 92.0f)
            {
                g.setColour (juce::Colour (0xffa1a1aa).withAlpha (alpha));
                g.drawText (freqText,
                            juce::Rectangle<float> (r.getRight() - rightPad - driveW - freqW - 2.0f, r.getY(), freqW, r.getHeight()),
                            juce::Justification::centredRight, false);
            }
        }

    private:
        int bandId = 1;
        bool isSelected = false;
        float freq = 1000.0f;
        float drive = 0.0f;
        bool isBandEnabled = true;
    };

    void updateToggleButtonStyles()
    {
        inToggleBtn.setActiveStyle (spectrumView == SpectrumView::In,
                                    juce::Colour (0xff082f49),
                                    juce::Colour (0xff7dd3fc),
                                    juce::Colour (0x990ea5e9));
        outToggleBtn.setActiveStyle (spectrumView == SpectrumView::Out,
                                     juce::Colour (0xff022c22),
                                     juce::Colour (0xff6ee7b7),
                                     juce::Colour (0x9910b981));
    }

    void refreshBandSnapshots()
    {
        for (int i = 0; i < kNumBands; ++i)
        {
            const auto& ptrs = bandAtomPtrs[static_cast<size_t> (i)];
            auto& snap = bandSnapshots[static_cast<size_t> (i)];

            snap.freq    = ptrs.freq->load (std::memory_order_relaxed);
            snap.q       = ptrs.q->load (std::memory_order_relaxed);
            snap.drive   = ptrs.drive->load (std::memory_order_relaxed);
            snap.mode    = static_cast<int> (std::lround (ptrs.mode->load (std::memory_order_relaxed)));
            snap.routing = static_cast<int> (std::lround (ptrs.routing->load (std::memory_order_relaxed)));
            snap.enabled = ptrs.enabled->load (std::memory_order_relaxed) >= 0.5f;

            bandChips[i]->updateState (selectedBandId == (i + 1), snap.freq, snap.drive, snap.enabled);
        }
    }

    void pullFifoIntoRing (SpectrumFifo& fifo, std::vector<float>& ring, int& writePos)
    {
        const int pulled = fifo.pullAvailable (tempPullBuffer.data(), static_cast<int> (tempPullBuffer.size()));
        for (int i = 0; i < pulled; ++i)
        {
            ring[static_cast<size_t> (writePos)] = tempPullBuffer[static_cast<size_t> (i)];
            writePos = (writePos + 1) & (kFftSize - 1);
        }
    }

    void computeActiveSpectrum (const std::vector<float>& ring, int writePos)
    {
        for (int i = 0; i < kFftSize; ++i)
        {
            const int idx = (writePos + i) & (kFftSize - 1);
            fftWorkspace[static_cast<size_t> (i)] = ring[static_cast<size_t> (idx)];
        }
        std::fill (fftWorkspace.begin() + kFftSize, fftWorkspace.end(), 0.0f);

        hannWindow.multiplyWithWindowingTable (fftWorkspace.data(), kFftSize);
        forwardFFT.performFrequencyOnlyForwardTransform (fftWorkspace.data());

        const int numBins = kFftSize / 2;
        const float normFactor = static_cast<float> (kFftSize) * 0.25f;
        const double sr = std::max (8000.0, processor.getCurrentSampleRate());
        const int numPoints = std::max (64, plotBounds.getWidth() / 2);
        if (static_cast<int> (smoothedSpectrumDb.size()) != numPoints)
            smoothedSpectrumDb.assign (static_cast<size_t> (numPoints), kMinDb);

        const double logMin = std::log10 (static_cast<double> (kMinFreqHz));
        const double logMax = std::log10 (static_cast<double> (kMaxFreqHz));

        for (int i = 0; i < numPoints; ++i)
        {
            const double frac = static_cast<double> (i) / static_cast<double> (numPoints - 1);
            const double freq = std::pow (10.0, logMin + frac * (logMax - logMin));
            const double binFloat = (freq * static_cast<double> (kFftSize)) / sr;

            const int b0 = std::clamp (static_cast<int> (std::floor (binFloat)), 0, numBins - 1);
            const int b1 = std::clamp (b0 + 1, 0, numBins - 1);
            const float t = static_cast<float> (binFloat - std::floor (binFloat));

            const float mag0 = fftWorkspace[static_cast<size_t> (b0)] / normFactor;
            const float mag1 = fftWorkspace[static_cast<size_t> (b1)] / normFactor;

            const float db0 = juce::Decibels::gainToDecibels (mag0, kMinDb);
            const float db1 = juce::Decibels::gainToDecibels (mag1, kMinDb);
            const float db = std::clamp (db0 + (db1 - db0) * t, kMinDb, kMaxDb);

            auto& prev = smoothedSpectrumDb[static_cast<size_t> (i)];
            prev = prev * 0.35f + db * 0.65f;
        }
    }

    void timerCallback() override
    {
        auto& dsp = processor.getDSP();
        pullFifoIntoRing (dsp.getInFifo(), inRingBuffer, inWritePos);
        pullFifoIntoRing (dsp.getOutFifo(), outRingBuffer, outWritePos);

        if (plotBounds.getWidth() > 4)
        {
            if (spectrumView == SpectrumView::In)
                computeActiveSpectrum (inRingBuffer, inWritePos);
            else
                computeActiveSpectrum (outRingBuffer, outWritePos);
        }

        refreshBandSnapshots();
        repaint();
    }

    float freqToX (float freqHz, float leftX, float width) const noexcept
    {
        const float logMin = std::log10 (kMinFreqHz);
        const float logMax = std::log10 (kMaxFreqHz);
        const float norm = (std::log10 (std::clamp (freqHz, kMinFreqHz, kMaxFreqHz)) - logMin) / (logMax - logMin);
        return leftX + norm * width;
    }

    juce::Point<float> getBandNodePosition (int bandIndexZeroBased) const noexcept
    {
        const auto& snap = bandSnapshots[static_cast<size_t> (bandIndexZeroBased)];
        const float x = freqToX (snap.freq, static_cast<float> (plotBounds.getX()), static_cast<float> (plotBounds.getWidth()));
        const float baseY = static_cast<float> (plotBounds.getY()) + static_cast<float> (plotBounds.getHeight()) * 0.90f;
        const float peakLift = (snap.drive / kMaxDriveDb) * (static_cast<float> (plotBounds.getHeight()) * 0.725f);
        return { x, baseY - peakLift };
    }

    int findHitBand (juce::Point<float> pos) const noexcept
    {
        const float maxDistSq = 16.0f * 16.0f;

        // Prioritize currently selected band if within hit radius
        const int selIdx = selectedBandId - 1;
        if (selIdx >= 0 && selIdx < kNumBands)
        {
            if (getBandNodePosition (selIdx).getDistanceSquaredFrom (pos) <= maxDistSq)
                return selectedBandId;
        }

        int bestBand = -1;
        float bestDistSq = maxDistSq;
        for (int i = 0; i < kNumBands; ++i)
        {
            const float dSq = getBandNodePosition (i).getDistanceSquaredFrom (pos);
            if (dSq <= bestDistSq)
            {
                bestDistSq = dSq;
                bestBand = i + 1;
            }
        }
        return bestBand;
    }

    void applyPositionToBand (int bandId, juce::Point<float> pos)
    {
        if (plotBounds.getWidth() <= 0 || plotBounds.getHeight() <= 0)
            return;

        const float normX = std::clamp ((pos.x - static_cast<float> (plotBounds.getX()))
                                        / static_cast<float> (plotBounds.getWidth()), 0.0f, 1.0f);
        const float logMin = std::log10 (kMinFreqHz);
        const float logMax = std::log10 (kMaxFreqHz);
        const float newFreq = std::clamp (std::pow (10.0f, logMin + normX * (logMax - logMin)), kMinFreqHz, kMaxFreqHz);

        const float baseY = static_cast<float> (plotBounds.getY()) + static_cast<float> (plotBounds.getHeight()) * 0.90f;
        const float maxLift = static_cast<float> (plotBounds.getHeight()) * 0.725f;
        const float rawDrive = ((baseY - pos.y) / std::max (1.0f, maxLift)) * kMaxDriveDb;
        const float newDrive = std::round (std::clamp (rawDrive, kMinDriveDb, kMaxDriveDb) * 10.0f) / 10.0f;

        if (auto* freqParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (bandId - 1, "freq")))
            freqParam->setValueNotifyingHost (freqParam->convertTo0to1 (newFreq));

        if (auto* driveParam = apvts.getParameter (ARExciterAudioProcessor::bandParamId (bandId - 1, "drive")))
            driveParam->setValueNotifyingHost (driveParam->convertTo0to1 (newDrive));
    }

    void drawHzRuler (juce::Graphics& g) const
    {
        static constexpr std::array<std::pair<float, const char*>, 11> kFreqTicks {{
            { 10.0f,    "10"  },
            { 20.0f,    "20"  },
            { 50.0f,    "50"  },
            { 100.0f,   "100" },
            { 200.0f,   "200" },
            { 500.0f,   "500" },
            { 1000.0f,  "1k"  },
            { 2000.0f,  "2k"  },
            { 5000.0f,  "5k"  },
            { 10000.0f, "10k" },
            { 20000.0f, "20k" }
        }};

        g.setColour (juce::Colour (0xff18181b));
        g.drawHorizontalLine (hzRulerBounds.getBottom(),
                              static_cast<float> (hzRulerBounds.getX() - 40),
                              static_cast<float> (hzRulerBounds.getRight()));

        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
        g.setColour (juce::Colour (0xff71717a));

        const float left = static_cast<float> (hzRulerBounds.getX());
        const float w = static_cast<float> (hzRulerBounds.getWidth());

        for (size_t i = 0; i < kFreqTicks.size(); ++i)
        {
            const float x = freqToX (kFreqTicks[i].first, left, w);
            const char* label = kFreqTicks[i].second;

            if (i == 0)
            {
                g.drawText (label, juce::Rectangle<float> (x, static_cast<float> (hzRulerBounds.getY()), 30.0f, 14.0f),
                            juce::Justification::centredLeft, false);
            }
            else if (i == kFreqTicks.size() - 1)
            {
                g.drawText (label, juce::Rectangle<float> (x - 30.0f, static_cast<float> (hzRulerBounds.getY()), 30.0f, 14.0f),
                            juce::Justification::centredRight, false);
            }
            else
            {
                g.drawText (label, juce::Rectangle<float> (x - 16.0f, static_cast<float> (hzRulerBounds.getY()), 32.0f, 14.0f),
                            juce::Justification::centred, false);
            }
        }
    }

    void drawDbRuler (juce::Graphics& g) const
    {
        static constexpr std::array<int, 7> kDbTicks { 0, -15, -30, -45, -60, -75, -90 };

        g.setColour (juce::Colour (0xcc27272a));
        g.drawVerticalLine (dbRulerBounds.getRight() - 1,
                            static_cast<float> (dbRulerBounds.getY()),
                            static_cast<float> (dbRulerBounds.getBottom()));

        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.0f, juce::Font::plain)));

        const float top = static_cast<float> (dbRulerBounds.getY());
        const float h = static_cast<float> (dbRulerBounds.getHeight());

        for (int db : kDbTicks)
        {
            const float norm = (kMaxDb - static_cast<float> (db)) / (kMaxDb - kMinDb);
            const float y = top + norm * h;
            const float labelY = (db == 0) ? y : ((db == -90) ? (y - 10.0f) : (y - 5.0f));

            g.setColour (juce::Colour (0xff71717a));
            g.drawText (juce::String (db),
                        juce::Rectangle<float> (static_cast<float> (dbRulerBounds.getX()),
                                                labelY,
                                                static_cast<float> (dbRulerBounds.getWidth() - 8),
                                                10.0f),
                        juce::Justification::centredRight, false);

            g.setColour (juce::Colour (0xff3f3f46));
            g.drawHorizontalLine (juce::roundToInt (y),
                                  static_cast<float> (dbRulerBounds.getRight() - 5),
                                  static_cast<float> (dbRulerBounds.getRight() - 1));
        }
    }

    void drawPlotArea (juce::Graphics& g) const
    {
        if (plotBounds.getWidth() <= 4 || plotBounds.getHeight() <= 4)
            return;

        juce::Graphics::ScopedSaveState scoped (g);
        g.reduceClipRegion (plotBounds);

        const float left = static_cast<float> (plotBounds.getX());
        const float top = static_cast<float> (plotBounds.getY());
        const float w = static_cast<float> (plotBounds.getWidth());
        const float h = static_cast<float> (plotBounds.getHeight());
        const float bottom = top + h;

        // Grid lines: Horizontal dB
        static constexpr std::array<int, 7> kDbTicks { 0, -15, -30, -45, -60, -75, -90 };
        for (int db : kDbTicks)
        {
            const float y = top + ((kMaxDb - static_cast<float> (db)) / (kMaxDb - kMinDb)) * h;
            g.setColour (db == -45 ? juce::Colour (0xff262b35) : juce::Colour (0xff181c23));
            g.drawLine (left, y, left + w, y, 1.0f);
        }

        // Grid lines: Vertical log frequency
        static constexpr std::array<float, 11> kFreqLines {
            10.0f, 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f
        };
        g.setColour (juce::Colour (0xff181c23));
        for (float f : kFreqLines)
        {
            const float x = freqToX (f, left, w);
            g.drawLine (x, top, x, bottom, 1.0f);
        }

        // Real-time Spectrum Line + Gradient Fill
        if (smoothedSpectrumDb.size() >= 2)
        {
            const juce::Colour lineColour = (spectrumView == SpectrumView::In)
                                                ? juce::Colour (0xff38bdf8)
                                                : juce::Colour (0xff34d399);

            juce::Path linePath;
            const size_t n = smoothedSpectrumDb.size();
            for (size_t i = 0; i < n; ++i)
            {
                const float x = left + (static_cast<float> (i) / static_cast<float> (n - 1)) * w;
                const float norm = (smoothedSpectrumDb[i] - kMinDb) / (kMaxDb - kMinDb);
                const float y = bottom - norm * h;
                if (i == 0)
                    linePath.startNewSubPath (x, y);
                else
                    linePath.lineTo (x, y);
            }

            juce::Path fillPath (linePath);
            fillPath.lineTo (left + w, bottom);
            fillPath.lineTo (left, bottom);
            fillPath.closeSubPath();

            juce::ColourGradient fillGrad (lineColour.withAlpha (spectrumView == SpectrumView::In ? 0.14f : 0.16f),
                                           left, top,
                                           lineColour.withAlpha (0.0f),
                                           left, bottom, false);
            g.setGradientFill (fillGrad);
            g.fillPath (fillPath);

            g.setColour (lineColour);
            g.strokePath (linePath, juce::PathStrokeType (1.75f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Draw 7 continuous bell curves (draw unselected first, selected last on top)
        std::array<int, kNumBands> drawOrder { 0, 1, 2, 3, 4, 5, 6 };
        std::stable_sort (drawOrder.begin(), drawOrder.end(), [this] (int a, int b)
        {
            const bool aSel = (a + 1 == selectedBandId);
            const bool bSel = (b + 1 == selectedBandId);
            if (aSel != bSel)
                return ! aSel;
            return a < b;
        });

        const float baseY = top + h * 0.90f;
        const float maxLift = h * 0.725f;
        const float logMin = std::log10 (kMinFreqHz);
        const float logMax = std::log10 (kMaxFreqHz);

        for (int idx : drawOrder)
        {
            const auto& meta = kDefaultBandMetadata[static_cast<size_t> (idx)];
            const auto& snap = bandSnapshots[static_cast<size_t> (idx)];
            const bool isSel = (idx + 1 == selectedBandId);

            const bool isModified = snap.drive > 0.05f
                                    || std::lround (snap.freq) != static_cast<long> (std::lround (meta.defaultFreq))
                                    || std::abs (snap.q - meta.defaultQ) > 0.01f
                                    || snap.mode != static_cast<int> (meta.defaultMode)
                                    || snap.routing != static_cast<int> (meta.defaultRouting);

            const juce::Colour bandCol (meta.colorArgb);
            const juce::Colour strokeBaseCol = isModified ? bandCol : juce::Colours::white;
            const float peakLift = (snap.drive / kMaxDriveDb) * maxLift;
            const auto nodePos = getBandNodePosition (idx);

            // Build curve points ensuring exact center frequency sample is included
            constexpr int kSteps = 200;
            std::vector<float> sampleXs;
            sampleXs.reserve (kSteps + 2);
            bool insertedCenter = false;
            const float xNormCenter = std::clamp ((nodePos.x - left) / std::max (1.0f, w), 0.0f, 1.0f);
            for (int s = 0; s <= kSteps; ++s)
            {
                const float xn = static_cast<float> (s) / static_cast<float> (kSteps);
                if (! insertedCenter && xn >= xNormCenter)
                {
                    if (std::abs (xn - xNormCenter) > 0.0005f)
                        sampleXs.push_back (xNormCenter);
                    insertedCenter = true;
                }
                sampleXs.push_back (xn);
            }
            if (! insertedCenter)
                sampleXs.push_back (xNormCenter);

            juce::Path curvePath;
            for (size_t s = 0; s < sampleXs.size(); ++s)
            {
                const float xn = sampleXs[s];
                const float px = left + xn * w;
                const float f = std::pow (10.0f, logMin + xn * (logMax - logMin));
                const float ratio = f / snap.freq - snap.freq / f;
                const float amp = 1.0f / (1.0f + (snap.q * ratio) * (snap.q * ratio));
                const float py = baseY - amp * peakLift;

                if (s == 0)
                    curvePath.startNewSubPath (px, py);
                else
                    curvePath.lineTo (px, py);
            }

            if (snap.drive > 0.05f)
            {
                juce::Path areaPath (curvePath);
                areaPath.lineTo (left + w, baseY);
                areaPath.lineTo (left, baseY);
                areaPath.closeSubPath();

                const float fillAlpha = snap.enabled ? (isSel ? 0.14f : 0.05f) : 0.02f;
                g.setColour (bandCol.withAlpha (fillAlpha));
                g.fillPath (areaPath);
            }

            const float strokeAlpha = snap.enabled
                                          ? (isModified ? (isSel ? 1.0f : 0.70f) : (isSel ? 0.85f : 0.40f))
                                          : 0.18f;

            g.setColour (strokeBaseCol.withAlpha (strokeAlpha));
            g.strokePath (curvePath, juce::PathStrokeType (isSel ? 2.1f : 1.25f));

            // Q halo ring on selected band
            if (isSel)
            {
                const float qHaloR = std::clamp (16.0f / std::sqrt (snap.q), 7.0f, 20.0f);
                g.setColour (bandCol.withAlpha (snap.enabled ? 0.50f : 0.20f));
                g.drawEllipse (nodePos.x - qHaloR, nodePos.y - qHaloR, qHaloR * 2.0f, qHaloR * 2.0f, 1.2f);
            }

            // Outer node glow
            const float outerR = isSel ? 9.5f : 7.2f;
            g.setColour (bandCol.withAlpha (snap.enabled ? (isSel ? 0.35f : 0.24f) : 0.08f));
            g.fillEllipse (nodePos.x - outerR, nodePos.y - outerR, outerR * 2.0f, outerR * 2.0f);

            // Core node dot
            const float coreR = isSel ? 6.2f : 4.8f;
            g.setColour (bandCol.withAlpha (snap.enabled ? 1.0f : 0.30f));
            g.fillEllipse (nodePos.x - coreR, nodePos.y - coreR, coreR * 2.0f, coreR * 2.0f);

            g.setColour (isSel ? juce::Colours::white : juce::Colour (0xff09090b));
            g.drawEllipse (nodePos.x - coreR, nodePos.y - coreR, coreR * 2.0f, coreR * 2.0f, isSel ? 1.7f : 1.4f);
        }
    }

    ARExciterAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& apvts;

    juce::dsp::FFT forwardFFT;
    juce::dsp::WindowingFunction<float> hannWindow;

    std::vector<float> inRingBuffer;
    std::vector<float> outRingBuffer;
    std::vector<float> tempPullBuffer;
    std::vector<float> fftWorkspace;
    std::vector<float> smoothedSpectrumDb;
    int inWritePos = 0;
    int outWritePos = 0;

    SpectrumView spectrumView = SpectrumView::Out;
    int selectedBandId = 1;
    int draggingBandId = -1;

    ToggleSwitchButton inToggleBtn;
    ToggleSwitchButton outToggleBtn;
    juce::OwnedArray<BandChipButton> bandChips;

    std::array<BandAtomPtrs, kNumBands> bandAtomPtrs {};
    std::array<BandSnapshot, kNumBands> bandSnapshots {};

    juce::Rectangle<int> hzRulerBounds;
    juce::Rectangle<int> dbRulerBounds;
    juce::Rectangle<int> plotBounds;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrumAnalyzerComponent)
};

} // namespace ar_exciter
