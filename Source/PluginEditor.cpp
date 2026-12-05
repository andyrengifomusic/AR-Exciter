#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

ARExciterAudioProcessorEditor::ARExciterAudioProcessorEditor (ARExciterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      audioProcessor (p),
      apvts (p.getAPVTS()),
      spectrumAnalyzer (p)
{
    setLookAndFeel (&lookAndFeel);

    // Global compact IN & MIX controls
    auto setupCompactGlobalSlider = [this] (juce::Label& nameLbl, const juce::String& nameText,
                                            juce::Slider& slider, juce::Label& valLbl,
                                            juce::Colour trackCol, juce::Colour valCol,
                                            double resetVal)
    {
        nameLbl.setText (nameText, juce::dontSendNotification);
        nameLbl.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::bold)));
        nameLbl.setColour (juce::Label::textColourId, juce::Colour (0xffa1a1aa));
        nameLbl.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (nameLbl);

        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setDoubleClickReturnValue (true, resetVal);
        slider.setColour (juce::Slider::trackColourId, trackCol);
        slider.setColour (juce::Slider::thumbColourId, juce::Colour (0xffe4e4e7));
        addAndMakeVisible (slider);

        valLbl.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::bold)));
        valLbl.setColour (juce::Label::textColourId, valCol);
        valLbl.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (valLbl);
    };

    setupCompactGlobalSlider (inLabel, "IN", inSlider, inValueLabel,
                              juce::Colour (0xff71717a), juce::Colour (0xffe4e4e7), 0.0);
    setupCompactGlobalSlider (mixLabel, "MIX", mixSlider, mixValueLabel,
                              juce::Colour (0xff10b981), juce::Colour (0xff34d399), 100.0);

    inAttachment  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, "inputGain", inSlider);
    mixAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, "mix", mixSlider);

    // Spectrum Analyzer
    addAndMakeVisible (spectrumAnalyzer);
    spectrumAnalyzer.onBandSelected = [this] (int bandId)
    {
        bindActiveBand (bandId);
    };

    // Active Band Header
    bandTitleLabel.setFont (juce::Font (juce::FontOptions (13.5f, juce::Font::bold)));
    bandTitleLabel.setColour (juce::Label::textColourId, juce::Colour (0xfff4f4f5));
    bandTitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (bandTitleLabel);

    bandIndexLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::plain)));
    bandIndexLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa1a1aa));
    bandIndexLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (bandIndexLabel);

    // Active / Solo+ / Solo Buttons
    activeButton.setFontSize (11.0f, true);
    activeButton.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    activeButton.onClick = [this]
    {
        toggleBoolParam (ARExciterAudioProcessor::bandParamId (activeBandId - 1, "enabled"));
    };
    addAndMakeVisible (activeButton);

    soloPlusButton.setButtonText ("SOLO+");
    soloPlusButton.setFontSize (11.0f, true);
    soloPlusButton.setTooltip ("Aisla solo los armonicos de esta banda sobre el audio original");
    soloPlusButton.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    soloPlusButton.onClick = [this]
    {
        const auto soloPlusId = ARExciterAudioProcessor::bandParamId (activeBandId - 1, "soloPlus");
        const auto soloId     = ARExciterAudioProcessor::bandParamId (activeBandId - 1, "solo");
        auto* soloPlusParam = apvts.getParameter (soloPlusId);
        auto* soloParam     = apvts.getParameter (soloId);
        if (soloPlusParam != nullptr)
        {
            const bool next = soloPlusParam->getValue() < 0.5f;
            soloPlusParam->beginChangeGesture();
            soloPlusParam->setValueNotifyingHost (next ? 1.0f : 0.0f);
            soloPlusParam->endChangeGesture();

            if (next && soloParam != nullptr && soloParam->getValue() >= 0.5f)
            {
                soloParam->beginChangeGesture();
                soloParam->setValueNotifyingHost (0.0f);
                soloParam->endChangeGesture();
            }
        }
    };
    addAndMakeVisible (soloPlusButton);

    soloButton.setButtonText ("SOLO");
    soloButton.setFontSize (11.0f, true);
    soloButton.setTooltip ("Silencia el fondo y escucha unicamente el rango filtrado de esta banda");
    soloButton.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    soloButton.onClick = [this]
    {
        const auto soloId     = ARExciterAudioProcessor::bandParamId (activeBandId - 1, "solo");
        const auto soloPlusId = ARExciterAudioProcessor::bandParamId (activeBandId - 1, "soloPlus");
        auto* soloParam     = apvts.getParameter (soloId);
        auto* soloPlusParam = apvts.getParameter (soloPlusId);
        if (soloParam != nullptr)
        {
            const bool next = soloParam->getValue() < 0.5f;
            soloParam->beginChangeGesture();
            soloParam->setValueNotifyingHost (next ? 1.0f : 0.0f);
            soloParam->endChangeGesture();

            if (next && soloPlusParam != nullptr && soloPlusParam->getValue() >= 0.5f)
            {
                soloPlusParam->beginChangeGesture();
                soloPlusParam->setValueNotifyingHost (0.0f);
                soloPlusParam->endChangeGesture();
            }
        }
    };
    addAndMakeVisible (soloButton);

    // Harmonic Drive + Algorithm
    driveHeaderLabel.setText ("HARMONIC DRIVE", juce::dontSendNotification);
    driveHeaderLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    driveHeaderLabel.setColour (juce::Label::textColourId, juce::Colour (0xffd4d4d8));
    driveHeaderLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (driveHeaderLabel);

    driveSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    driveSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    driveSlider.setDoubleClickReturnValue (true, 0.0);
    driveSlider.setColour (juce::Slider::trackColourId, juce::Colour (0xfff59e0b));
    driveSlider.setColour (juce::Slider::thumbColourId, juce::Colour (0xfffbbf24));
    addAndMakeVisible (driveSlider);

    driveMinLabel.setText ("0 dB", juce::dontSendNotification);
    driveMinLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
    driveMinLabel.setColour (juce::Label::textColourId, juce::Colour (0xff71717a));
    driveMinLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (driveMinLabel);

    driveValueLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.5f, juce::Font::bold)));
    driveValueLabel.setColour (juce::Label::textColourId, juce::Colour (0xfffcd34d));
    driveValueLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (driveValueLabel);

    driveMaxLabel.setText ("+24 dB", juce::dontSendNotification);
    driveMaxLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
    driveMaxLabel.setColour (juce::Label::textColourId, juce::Colour (0xff71717a));
    driveMaxLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (driveMaxLabel);

    algoHeaderLabel.setText ("HARMONIC ALGORITHM", juce::dontSendNotification);
    algoHeaderLabel.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    algoHeaderLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa1a1aa));
    algoHeaderLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (algoHeaderLabel);

    const auto& modeNames = ar_exciter::getSaturationModeNames();
    for (int i = 0; i < modeNames.size(); ++i)
        algoComboBox.addItem (modeNames[i], i + 1);
    algoComboBox.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (algoComboBox);

    // Frequency & Q Sliders
    freqLabel.setText ("FREQ", juce::dontSendNotification);
    freqLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
    freqLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa1a1aa));
    freqLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (freqLabel);

    freqSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    freqSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    freqSlider.setColour (juce::Slider::trackColourId, juce::Colour (0xffa1a1aa));
    freqSlider.setColour (juce::Slider::thumbColourId, juce::Colour (0xffe4e4e7));
    addAndMakeVisible (freqSlider);

    freqValueLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.5f, juce::Font::bold)));
    freqValueLabel.setColour (juce::Label::textColourId, juce::Colour (0xffe4e4e7));
    freqValueLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (freqValueLabel);

    qLabel.setText ("Q / WIDTH", juce::dontSendNotification);
    qLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));
    qLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa1a1aa));
    qLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (qLabel);

    qSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    qSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    qSlider.setColour (juce::Slider::trackColourId, juce::Colour (0xffa1a1aa));
    qSlider.setColour (juce::Slider::thumbColourId, juce::Colour (0xffe4e4e7));
    addAndMakeVisible (qSlider);

    qValueLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.5f, juce::Font::bold)));
    qValueLabel.setColour (juce::Label::textColourId, juce::Colour (0xffe4e4e7));
    qValueLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (qValueLabel);

    // Routing Stereo / Mid / Side + Rotary OUT Knob
    routingHeaderLabel.setText ("ROUTING (STEREO / M-S)", juce::dontSendNotification);
    routingHeaderLabel.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
    routingHeaderLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa1a1aa));
    routingHeaderLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (routingHeaderLabel);

    const auto& routingNames = ar_exciter::getChannelRoutingNames();
    for (int i = 0; i < 3; ++i)
    {
        routingButtons[static_cast<size_t> (i)].setButtonText (routingNames[i]);
        routingButtons[static_cast<size_t> (i)].setFontSize (10.0f, true);
        routingButtons[static_cast<size_t> (i)].setMouseCursor (juce::MouseCursor::PointingHandCursor);
        routingButtons[static_cast<size_t> (i)].onClick = [this, i] { setRoutingParam (i); };
        addAndMakeVisible (routingButtons[static_cast<size_t> (i)]);
    }

    outKnob.setTooltip ("Output Gain (doble clic = 0 dB)");
    addAndMakeVisible (outKnob);
    outAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, "outputGain", outKnob);

    // Resize limits & grip
    resizeConstrainer.setSizeLimits (660, 470, 1440, 860);
    addAndMakeVisible (resizeCorner);

    const int initW = std::clamp (audioProcessor.uiEditorWidth.load (std::memory_order_relaxed), 660, 1440);
    const int initH = std::clamp (audioProcessor.uiEditorHeight.load (std::memory_order_relaxed), 470, 860);

    bindActiveBand (spectrumAnalyzer.getSelectedBandId());
    setResizable (true, true);
    setResizeLimits (660, 470, 1440, 860);
    setSize (initW, initH);

    startTimerHz (24);
}

ARExciterAudioProcessorEditor::~ARExciterAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void ARExciterAudioProcessorEditor::toggleBoolParam (const juce::String& paramId)
{
    if (auto* param = apvts.getParameter (paramId))
    {
        const bool next = param->getValue() < 0.5f;
        param->beginChangeGesture();
        param->setValueNotifyingHost (next ? 1.0f : 0.0f);
        param->endChangeGesture();
    }
}

void ARExciterAudioProcessorEditor::setRoutingParam (int routingIndex)
{
    const auto paramId = ARExciterAudioProcessor::bandParamId (activeBandId - 1, "routing");
    if (auto* param = apvts.getParameter (paramId))
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->convertTo0to1 (static_cast<float> (routingIndex)));
        param->endChangeGesture();
    }
}

void ARExciterAudioProcessorEditor::bindActiveBand (int bandId)
{
    activeBandId = std::clamp (bandId, 1, ar_exciter::kNumBands);
    const int idx = activeBandId - 1;
    const auto& meta = ar_exciter::kDefaultBandMetadata[static_cast<size_t> (idx)];

    // Reset attachments before creating new ones
    bandDriveAttachment.reset();
    bandFreqAttachment.reset();
    bandQAttachment.reset();
    bandModeAttachment.reset();

    bandDriveAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ARExciterAudioProcessor::bandParamId (idx, "drive"), driveSlider);
    bandFreqAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ARExciterAudioProcessor::bandParamId (idx, "freq"), freqSlider);
    bandQAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ARExciterAudioProcessor::bandParamId (idx, "q"), qSlider);
    bandModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        apvts, ARExciterAudioProcessor::bandParamId (idx, "mode"), algoComboBox);

    freqSlider.setDoubleClickReturnValue (true, meta.defaultFreq);
    qSlider.setDoubleClickReturnValue (true, meta.defaultQ);

    bandTitleLabel.setText (juce::String (meta.name).toUpperCase(), juce::dontSendNotification);
    bandIndexLabel.setText (
        "Banda " + juce::String (activeBandId)
            + " de " + juce::String (ar_exciter::kNumBands),
                            juce::dontSendNotification);

    refreshControlReadouts();
    repaint();
}

void ARExciterAudioProcessorEditor::refreshControlReadouts()
{
    const float inVal = apvts.getRawParameterValue ("inputGain")->load (std::memory_order_relaxed);
    inValueLabel.setText ((inVal > 0.05f ? "+" : "") + juce::String (inVal, 1) + " dB", juce::dontSendNotification);

    const float mixVal = apvts.getRawParameterValue ("mix")->load (std::memory_order_relaxed);
    mixValueLabel.setText (juce::String (juce::roundToInt (mixVal)) + "%", juce::dontSendNotification);

    const int idx = activeBandId - 1;
    const float driveVal = apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (idx, "drive"))->load (std::memory_order_relaxed);
    const float freqVal  = apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (idx, "freq"))->load (std::memory_order_relaxed);
    const float qVal     = apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (idx, "q"))->load (std::memory_order_relaxed);
    const bool enabled = apvts.getRawParameterValue (
        ARExciterAudioProcessor::bandParamId (idx, "enabled"))
        ->load (std::memory_order_relaxed) >= 0.5f;
    const bool solo = apvts.getRawParameterValue (
        ARExciterAudioProcessor::bandParamId (idx, "solo"))
        ->load (std::memory_order_relaxed) >= 0.5f;
    const bool soloPlus = apvts.getRawParameterValue (
        ARExciterAudioProcessor::bandParamId (idx, "soloPlus"))
        ->load (std::memory_order_relaxed) >= 0.5f;
    const int routing    = static_cast<int> (std::lround (apvts.getRawParameterValue (ARExciterAudioProcessor::bandParamId (idx, "routing"))->load (std::memory_order_relaxed)));

    driveValueLabel.setText ("+" + juce::String (driveVal, 1) + " dB", juce::dontSendNotification);

    const juce::String freqStr = (freqVal >= 1000.0f)
                                     ? (juce::String (freqVal / 1000.0f, 1) + "k")
                                     : (juce::String (juce::roundToInt (freqVal)) + "Hz");
    freqValueLabel.setText (freqStr, juce::dontSendNotification);
    qValueLabel.setText ("Q " + juce::String (qVal, 2), juce::dontSendNotification);

    activeButton.setButtonText (enabled ? "ACTIVE" : "BYPASS");
    if (enabled)
        activeButton.setColors (juce::Colour (0x99022c22), juce::Colour (0xff059669), juce::Colour (0xff6ee7b7));
    else
        activeButton.setColors (juce::Colour (0xff27272a), juce::Colour (0xff3f3f46), juce::Colour (0xff71717a));

    if (soloPlus)
        soloPlusButton.setColors (juce::Colour (0x99083344), juce::Colour (0xff06b6d4), juce::Colour (0xff67e8f9));
    else
        soloPlusButton.setColors (juce::Colour (0xff27272a), juce::Colour (0xff3f3f46), juce::Colour (0xff71717a));

    if (solo)
        soloButton.setColors (
            juce::Colour (0x99451a03),
            juce::Colour (0xfff59e0b),
            juce::Colour (0xfffcd34d));
    else
        soloButton.setColors (
            juce::Colour (0xff27272a),
            juce::Colour (0xff3f3f46),
            juce::Colour (0xff71717a));

    for (int i = 0; i < 3; ++i)
    {
        const bool isSel = (routing == i);
        if (isSel)
            routingButtons[static_cast<size_t> (i)].setColors (juce::Colour (0xff3f3f46), juce::Colour (0xff52525b), juce::Colours::white);
        else
            routingButtons[static_cast<size_t> (i)].setColors (juce::Colours::transparentBlack, juce::Colours::transparentBlack, juce::Colour (0xffa1a1aa));
    }
}

void ARExciterAudioProcessorEditor::timerCallback()
{
    refreshControlReadouts();
}

void ARExciterAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Luxury Dark Chassis Gradient
    juce::ColourGradient chassisGrad (juce::Colour (0xff1c1e22), 0.0f, 0.0f,
                                      juce::Colour (0xff0e0f11), 0.0f, bounds.getBottom(), false);
    chassisGrad.addColour (0.45, juce::Colour (0xff141518));
    g.setGradientFill (chassisGrad);
    g.fillRect (bounds);

    // Subtle top specular highlight
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawHorizontalLine (0, 0.0f, bounds.getWidth());

    // Middle Panel Background
    if (! middlePanelBounds.isEmpty())
    {
        const auto mp = middlePanelBounds.toFloat();
        juce::ColourGradient panelGrad (juce::Colour (0xff181a1e), 0.0f, mp.getY(),
                                        juce::Colour (0xff111215), 0.0f, mp.getBottom(), false);
        g.setGradientFill (panelGrad);
        g.fillRoundedRectangle (mp, 10.0f);

        g.setColour (juce::Colour (0xcc27272a));
        g.drawRoundedRectangle (mp.reduced (0.5f), 10.0f, 1.0f);

        // Active band color indicator dot
        const auto& meta = ar_exciter::kDefaultBandMetadata[static_cast<size_t> (activeBandId - 1)];
        const float dotX = mp.getX() + 16.0f;
        const float dotY = mp.getY() + 18.0f;
        g.setColour (juce::Colour (meta.colorArgb));
        g.fillEllipse (dotX, dotY, 10.0f, 10.0f);

        // Vertical dividers between the 4 columns
        g.setColour (juce::Colour (0xcc27272a));
        const float col1End = static_cast<float> (bandTitleLabel.getRight() + 12);
        const float col3Start = static_cast<float> (freqLabel.getX() - 10);
        const float col4Start = static_cast<float> (routingHeaderLabel.getX() - 12);
        const float divTop = mp.getY() + 14.0f;
        const float divBot = mp.getBottom() - 14.0f;

        g.drawLine (col1End, divTop, col1End, divBot, 1.0f);
        g.drawLine (col3Start, divTop, col3Start, divBot, 1.0f);
        g.drawLine (col4Start, divTop, col4Start, divBot, 1.0f);

        // Routing pill container background
        if (! routingGroupBounds.isEmpty())
        {
            const auto rg = routingGroupBounds.toFloat();
            g.setColour (juce::Colour (0xff09090b));
            g.fillRoundedRectangle (rg, 4.0f);
            g.setColour (juce::Colour (0xff3f3f46));
            g.drawRoundedRectangle (rg.reduced (0.5f), 4.0f, 1.0f);
        }

        // Subtle divider above OUT knob
        const float outTop = static_cast<float> (outKnob.getY() - 5);
        g.setColour (juce::Colour (0x9927272a));
        g.drawLine (col4Start + 10.0f, outTop, mp.getRight() - 14.0f, outTop, 1.0f);
    }

    // Bottom Identity Branding ("A | R", "EXCITER", "Sonart.db")
    if (! brandingBounds.isEmpty())
    {
        const float cx = static_cast<float> (brandingBounds.getCentreX());
        float y = static_cast<float> (brandingBounds.getY() + 2);

        g.setColour (juce::Colour (0xffe4e4e7));
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.5f, juce::Font::bold)));
        g.drawText ("A | R", juce::Rectangle<float> (cx - 120.0f, y, 240.0f, 16.0f),
                    juce::Justification::centred, false);
        y += 19.0f;

        // Divider 1
        {
            juce::ColourGradient div1 (juce::Colours::transparentBlack, cx - 96.0f, y,
                                       juce::Colours::transparentBlack, cx + 96.0f, y, false);
            div1.addColour (0.5, juce::Colour (0xff52525b));
            g.setGradientFill (div1);
            g.fillRect (cx - 96.0f, y, 192.0f, 1.0f);
        }
        y += 4.0f;

        g.setColour (juce::Colour (0xffa1a1aa));
        g.setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
        g.drawText ("EXCITER", juce::Rectangle<float> (cx - 120.0f, y, 240.0f, 15.0f),
                    juce::Justification::centred, false);
        y += 18.0f;

        // Divider 2
        {
            juce::ColourGradient div2 (juce::Colours::transparentBlack, cx - 72.0f, y,
                                       juce::Colours::transparentBlack, cx + 72.0f, y, false);
            div2.addColour (0.5, juce::Colour (0xff3f3f46));
            g.setGradientFill (div2);
            g.fillRect (cx - 72.0f, y, 144.0f, 1.0f);
        }
        y += 4.0f;

        g.setColour (juce::Colour (0xff71717a));
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
        g.drawText ("Sonart.db", juce::Rectangle<float> (cx - 120.0f, y, 240.0f, 14.0f),
                    juce::Justification::centred, false);
    }
}

void ARExciterAudioProcessorEditor::resized()
{
    audioProcessor.uiEditorWidth.store  (getWidth(), std::memory_order_relaxed);
    audioProcessor.uiEditorHeight.store (getHeight(), std::memory_order_relaxed);

    auto area = getLocalBounds().reduced (18, 12);

    // Top compact IN / MIX bar (22px)
    auto topGlobalRow = area.removeFromTop (22);
    auto mixArea = topGlobalRow.removeFromRight (165);
    mixLabel.setBounds (mixArea.removeFromLeft (28));
    mixValueLabel.setBounds (mixArea.removeFromRight (40));
    mixSlider.setBounds (mixArea.reduced (2, 1));

    topGlobalRow.removeFromRight (14);
    auto inArea = topGlobalRow.removeFromRight (175);
    inLabel.setBounds (inArea.removeFromLeft (22));
    inValueLabel.setBounds (inArea.removeFromRight (52));
    inSlider.setBounds (inArea.reduced (2, 1));

    area.removeFromTop (6);

    // Bottom branding strip (70px)
    brandingBounds = area.removeFromBottom (70);
    area.removeFromBottom (10);

    // Middle control panel (175px)
    middlePanelBounds = area.removeFromBottom (175);
    area.removeFromBottom (12);

    // Spectrum analyzer fills remaining top height
    spectrumAnalyzer.setBounds (area);

    // Layout inside middlePanelBounds
    auto mp = middlePanelBounds.reduced (14, 14);

    // Column 1: Band info + Active / Solo+ / Solo (168px)
    auto col1 = mp.removeFromLeft (168);
    bandTitleLabel.setBounds (col1.getX() + 18, col1.getY(), col1.getWidth() - 22, 18);
    bandIndexLabel.setBounds (col1.getX() + 2, col1.getY() + 20, col1.getWidth() - 6, 16);

    auto col1Btns = col1.withTop (col1.getBottom() - 62);
    const int btnGap = 8;
    const int halfBtnW = (col1Btns.getWidth() - btnGap) / 2;
    activeButton.setBounds (col1Btns.getX(), col1Btns.getBottom() - 28, halfBtnW, 28);
    soloPlusButton.setBounds (col1Btns.getX() + halfBtnW + btnGap, col1Btns.getY(), halfBtnW, 27);
    soloButton.setBounds (col1Btns.getX() + halfBtnW + btnGap, col1Btns.getY() + 33, halfBtnW, 27);

    mp.removeFromLeft (22);

    // Column 4 (Right): Routing + Rotary OUT Knob (154px)
    auto col4 = mp.removeFromRight (154);
    routingHeaderLabel.setBounds (col4.removeFromTop (16));
    col4.removeFromTop (4);
    routingGroupBounds = col4.removeFromTop (28);
    auto rgInner = routingGroupBounds.reduced (2);
    const int rBtnW = rgInner.getWidth() / 3;
    for (int i = 0; i < 3; ++i)
    {
        const int x = rgInner.getX() + i * rBtnW;
        const int w = (i == 2) ? (rgInner.getRight() - x) : rBtnW;
        routingButtons[static_cast<size_t> (i)].setBounds (x, rgInner.getY(), w, rgInner.getHeight());
    }

    col4.removeFromTop (12);
    outKnob.setBounds (col4.withSizeKeepingCentre (68, 68));

    mp.removeFromRight (22);

    // Column 3 (Freq & Q): proportional right-center (192px, clamped cleanly on smaller widths)
    const int col3W = std::clamp (mp.getWidth() / 2 - 10, 155, 196);
    auto col3 = mp.removeFromRight (col3W);

    auto freqRow = col3.withHeight (26).withCentre ({ col3.getCentreX(), col3.getY() + col3.getHeight() / 3 });
    freqLabel.setBounds (freqRow.removeFromLeft (48));
    freqValueLabel.setBounds (freqRow.removeFromRight (52));
    freqSlider.setBounds (freqRow.reduced (2, 0));

    auto qRow = col3.withHeight (26).withCentre ({ col3.getCentreX(), col3.getY() + (col3.getHeight() * 2) / 3 });
    qLabel.setBounds (qRow.removeFromLeft (64));
    qValueLabel.setBounds (qRow.removeFromRight (46));
    qSlider.setBounds (qRow.reduced (2, 0));

    mp.removeFromRight (20);

    // Column 2 (Center-left): Harmonic Drive + Algorithm
    auto col2 = mp;
    driveHeaderLabel.setBounds (col2.removeFromTop (18));
    col2.removeFromTop (2);
    driveSlider.setBounds (col2.removeFromTop (24));

    auto driveReadoutRow = col2.removeFromTop (20);
    driveMinLabel.setBounds (driveReadoutRow.removeFromLeft (42));
    driveMaxLabel.setBounds (driveReadoutRow.removeFromRight (46));
    driveValueLabel.setBounds (driveReadoutRow);

    auto algoArea = col2.removeFromBottom (44);
    algoHeaderLabel.setBounds (algoArea.removeFromTop (16));
    algoArea.removeFromTop (3);
    algoComboBox.setBounds (algoArea.withSizeKeepingCentre (std::min (210, algoArea.getWidth()), 25));

    // Resize corner at bottom right
    resizeCorner.setBounds (getWidth() - 18, getHeight() - 18, 16, 16);
}
