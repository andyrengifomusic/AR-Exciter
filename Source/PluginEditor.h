#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "UI/RotaryKnob.h"
#include "UI/SpectrumAnalyzerComponent.h"
#include <array>
#include <memory>

class ARExciterAudioProcessorEditor : public juce::AudioProcessorEditor,
                                      private juce::Timer
{
public:
    explicit ARExciterAudioProcessorEditor (ARExciterAudioProcessor&);
    ~ARExciterAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class PillButton : public juce::TextButton
    {
    public:
        void setColors (juce::Colour bg, juce::Colour border, juce::Colour text)
        {
            bgCol = bg;
            borderCol = border;
            textCol = text;
            repaint();
        }

        void setFontSize (float size, bool bold = true)
        {
            fontSize = size;
            isBold = bold;
        }

        void paintButton (juce::Graphics& g, bool isOver, bool) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (isOver ? bgCol.brighter (0.12f) : bgCol);
            g.fillRoundedRectangle (r, 4.0f);

            g.setColour (borderCol);
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

            g.setColour (textCol);
            g.setFont (juce::Font (juce::FontOptions (fontSize, isBold ? juce::Font::bold : juce::Font::plain)));
            g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred, false);
        }

    private:
        juce::Colour bgCol { 0xff27272a };
        juce::Colour borderCol { 0xff3f3f46 };
        juce::Colour textCol { 0xffa1a1aa };
        float fontSize = 11.0f;
        bool isBold = true;
    };

    class ResizeGripCorner : public juce::ResizableCornerComponent
    {
    public:
        ResizeGripCorner (juce::Component* target, juce::ComponentBoundsConstrainer* constrainer)
            : juce::ResizableCornerComponent (target, constrainer), ownerTarget (target)
        {
        }

        void paint (juce::Graphics& g) override
        {
            const float w = static_cast<float> (getWidth());
            const float h = static_cast<float> (getHeight());

            g.setColour (isMouseOverOrDragging() ? juce::Colour (0xffe4e4e7) : juce::Colour (0xff71717a));
            g.drawLine (w - 3.0f, h - 11.0f, w - 11.0f, h - 3.0f, 1.3f);
            g.drawLine (w - 3.0f, h - 7.0f,  w - 7.0f,  h - 3.0f, 1.3f);
            g.drawLine (w - 3.0f, h - 3.5f,  w - 3.5f,  h - 3.0f, 1.3f);
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (ownerTarget != nullptr)
                ownerTarget->setSize (880, 560);
        }

    private:
        juce::Component* ownerTarget = nullptr;
    };

    void timerCallback() override;
    void bindActiveBand (int bandId);
    void refreshControlReadouts();
    void toggleBoolParam (const juce::String& paramId);
    void setRoutingParam (int routingIndex);

    ARExciterAudioProcessor& audioProcessor;
    juce::AudioProcessorValueTreeState& apvts;

    ar_exciter::ExciterLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 500 };

    // Top compact global input & mix bar
    juce::Label inLabel, inValueLabel;
    juce::Slider inSlider;
    juce::Label mixLabel, mixValueLabel;
    juce::Slider mixSlider;

    // Spectrum & 7-band interactive curve display
    ar_exciter::SpectrumAnalyzerComponent spectrumAnalyzer;

    // Middle panel: Active band controls
    int activeBandId = 1;

    juce::Label bandTitleLabel;
    juce::Label bandIndexLabel;
    PillButton activeButton;
    PillButton soloPlusButton;
    PillButton soloButton;

    juce::Label driveHeaderLabel;
    juce::Slider driveSlider;
    juce::Label driveMinLabel, driveValueLabel, driveMaxLabel;
    juce::Label algoHeaderLabel;
    juce::ComboBox algoComboBox;

    juce::Label freqLabel, freqValueLabel;
    juce::Slider freqSlider;
    juce::Label qLabel, qValueLabel;
    juce::Slider qSlider;

    juce::Label routingHeaderLabel;
    std::array<PillButton, 3> routingButtons;
    ar_exciter::RotaryKnob outKnob { "OUT", juce::Colour (0xfff59e0b) };

    // Attachments
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> mixAttachment;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> bandDriveAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> bandFreqAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> bandQAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> bandModeAttachment;

    // Cached layout rectangles for painting panels & branding
    juce::Rectangle<int> middlePanelBounds;
    juce::Rectangle<int> brandingBounds;
    juce::Rectangle<int> routingGroupBounds;

    juce::ComponentBoundsConstrainer resizeConstrainer;
    ResizeGripCorner resizeCorner { this, &resizeConstrainer };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ARExciterAudioProcessorEditor)
};
