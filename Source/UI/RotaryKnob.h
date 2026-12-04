#pragma once

#include <JuceHeader.h>
#include <cmath>
#include <algorithm>

namespace ar_exciter
{

class ExciterLookAndFeel : public juce::LookAndFeel_V4
{
public:
    ExciterLookAndFeel()
    {
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff0c0d10));
        setColour (juce::PopupMenu::textColourId, juce::Colour (0xffe4e4e7));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff27272a));
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colour (0xffffffff));
        setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff09090b));
        setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff3f3f46));
        setColour (juce::ComboBox::textColourId, juce::Colour (0xffe4e4e7));
        setColour (juce::ComboBox::arrowColourId, juce::Colour (0xffa1a1aa));
    }

    void drawLinearSlider (juce::Graphics& g,
                           int x, int y, int width, int height,
                           float sliderPos,
                           float minSliderPos,
                           float maxSliderPos,
                           const juce::Slider::SliderStyle style,
                           juce::Slider& slider) override
    {
        if (style != juce::Slider::LinearHorizontal)
        {
            LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);
            return;
        }

        const float trackH = 4.0f;
        const float cy = static_cast<float> (y) + static_cast<float> (height) * 0.5f;
        const float left = static_cast<float> (x) + 4.0f;
        const float right = static_cast<float> (x + width) - 4.0f;
        const float trackW = std::max (1.0f, right - left);
        const float clampedPos = std::clamp (sliderPos, left, std::max (left, right));
        const auto trackColour = slider.findColour (juce::Slider::trackColourId);
        const auto thumbColour = slider.findColour (juce::Slider::thumbColourId);

        // Background groove
        g.setColour (juce::Colour (0xff18181b));
        g.fillRoundedRectangle (left, cy - trackH * 0.5f, trackW, trackH, trackH * 0.5f);

        g.setColour (juce::Colour (0xff27272a));
        g.drawRoundedRectangle (left, cy - trackH * 0.5f, trackW, trackH, trackH * 0.5f, 1.0f);

        // Active fill
        const float activeW = std::max (0.0f, clampedPos - left);
        if (activeW > 0.5f)
        {
            g.setColour (trackColour);
            g.fillRoundedRectangle (left, cy - trackH * 0.5f, activeW, trackH, trackH * 0.5f);
        }

        // Thumb
        const bool isOver = slider.isMouseOverOrDragging();
        const float thumbR = isOver ? 6.0f : 5.2f;

        if (isOver)
        {
            g.setColour (thumbColour.withAlpha (0.25f));
            g.fillEllipse (clampedPos - thumbR - 3.0f, cy - thumbR - 3.0f, (thumbR + 3.0f) * 2.0f, (thumbR + 3.0f) * 2.0f);
        }

        g.setColour (thumbColour);
        g.fillEllipse (clampedPos - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);

        g.setColour (juce::Colour (0xff09090b));
        g.drawEllipse (clampedPos - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f, 1.2f);
    }

    void drawComboBox (juce::Graphics& g,
                       int width, int height,
                       bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox& box) override
    {
        juce::ignoreUnused (buttonX, buttonY, buttonW, buttonH);
        const auto bounds = juce::Rectangle<float> (0.5f, 0.5f,
                                                    static_cast<float> (width) - 1.0f,
                                                    static_cast<float> (height) - 1.0f);

        g.setColour (juce::Colour (0xff09090b));
        g.fillRoundedRectangle (bounds, 5.0f);

        g.setColour (isButtonDown || box.isMouseOver() ? juce::Colour (0xff52525b) : juce::Colour (0xff3f3f46));
        g.drawRoundedRectangle (bounds, 5.0f, 1.0f);

        // Chevron arrow
        const float arrowX = static_cast<float> (width) - 14.0f;
        const float arrowY = static_cast<float> (height) * 0.5f - 2.0f;
        juce::Path p;
        p.startNewSubPath (arrowX - 3.5f, arrowY);
        p.lineTo (arrowX, arrowY + 4.0f);
        p.lineTo (arrowX + 3.5f, arrowY);
        g.setColour (juce::Colour (0xffa1a1aa));
        g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override
    {
        return juce::Font (juce::FontOptions (12.0f, juce::Font::plain));
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (8, 1, box.getWidth() - 24, box.getHeight() - 2);
        label.setFont (getComboBoxFont (box));
    }
};

class RotaryKnob : public juce::Slider
{
public:
    explicit RotaryKnob (const juce::String& labelText = "OUT",
                         juce::Colour accent = juce::Colour (0xfff59e0b))
        : prefixText (labelText), accentColour (accent)
    {
        setSliderStyle (juce::Slider::RotaryVerticalDrag);
        setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                             juce::MathConstants<float>::pi * 2.75f,
                             true);
        setMouseDragSensitivity (160);
        setDoubleClickReturnValue (true, 0.0);
        setVelocityBasedMode (false);
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const float labelH = 14.0f;
        const auto knobArea = bounds.withTrimmedBottom (labelH);
        const float diameter = std::min (knobArea.getWidth(), knobArea.getHeight()) - 4.0f;
        const float r = std::max (8.0f, diameter * 0.5f);
        const float cx = knobArea.getCentreX();
        const float cy = knobArea.getCentreY();

        const auto params = getRotaryParameters();
        const double rangeLen = getMaximum() - getMinimum();
        const float norm = (rangeLen > 0.0)
            ? static_cast<float> ((getValue() - getMinimum()) / rangeLen)
            : 0.5f;
        const float angle = params.startAngleRadians + norm * (params.endAngleRadians - params.startAngleRadians);

        // Outer track arc
        const float arcR = r + 1.5f;
        juce::Path bgArc;
        bgArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, params.startAngleRadians, params.endAngleRadians, true);
        g.setColour (juce::Colour (0xff27272a));
        g.strokePath (bgArc, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Active bipolar arc from center (12 o'clock)
        const float zeroAngle = (params.startAngleRadians + params.endAngleRadians) * 0.5f;
        if (std::abs (angle - zeroAngle) > 0.01f)
        {
            juce::Path valArc;
            valArc.addCentredArc (cx, cy, arcR, arcR, 0.0f,
                                  std::min (zeroAngle, angle),
                                  std::max (zeroAngle, angle),
                                  true);
            g.setColour (accentColour.withAlpha (0.85f));
            g.strokePath (valArc, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Knob cap gradient
        const float capR = r - 2.5f;
        const auto capBounds = juce::Rectangle<float> (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);

        juce::ColourGradient grad (juce::Colour (0xff3f3f46), cx, cy - capR,
                                   juce::Colour (0xff09090b), cx, cy + capR, false);
        grad.addColour (0.45, juce::Colour (0xff27272a));
        g.setGradientFill (grad);
        g.fillEllipse (capBounds);

        g.setColour (juce::Colour (0xff3f3f46));
        g.drawEllipse (capBounds, 1.0f);

        // Top specular rim
        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.drawEllipse (capBounds.reduced (1.0f), 0.75f);

        // Pointer needle
        const float innerR = 2.0f;
        const float outerR = capR - 3.5f;
        const float sinA = std::sin (angle);
        const float cosA = std::cos (angle);

        juce::Path pointer;
        pointer.startNewSubPath (cx + sinA * innerR, cy - cosA * innerR);
        pointer.lineTo (cx + sinA * outerR, cy - cosA * outerR);

        g.setColour (accentColour);
        g.strokePath (pointer, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Bottom readout label ("OUT +0.0")
        const float val = static_cast<float> (getValue());
        const juce::String valStr = (val > 0.05f ? "+" : "") + juce::String (val, 1);

        auto boundsCopy = bounds;
        const auto textRect = boundsCopy.removeFromBottom (labelH);
        const auto monoFont = juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::bold));
        g.setFont (monoFont);

        const juce::String full = prefixText + " " + valStr;
        const float prefixW = static_cast<float> (monoFont.getStringWidth (prefixText + " "));

        const float totalW = static_cast<float> (monoFont.getStringWidth (full));
        const float startX = textRect.getCentreX() - totalW * 0.5f;

        g.setColour (juce::Colour (0xffa1a1aa));
        g.drawText (prefixText + " ", juce::Rectangle<float> (startX, textRect.getY(), prefixW, labelH),
                    juce::Justification::centredLeft, false);

        g.setColour (juce::Colour (0xffe4e4e7));
        g.drawText (valStr, juce::Rectangle<float> (startX + prefixW, textRect.getY(), totalW - prefixW + 4.0f, labelH),
                    juce::Justification::centredLeft, false);
    }

private:
    juce::String prefixText;
    juce::Colour accentColour;

};

} // namespace ar_exciter
