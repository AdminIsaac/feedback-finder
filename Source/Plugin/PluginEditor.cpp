#include "Plugin/PluginEditor.h"

namespace
{
    constexpr int headerHeight   = 40;
    constexpr int controlsHeight = 64;
    constexpr int sidePanelWidth = 240;
}

FeedbackFinderEditor::FeedbackFinderEditor (FeedbackFinderProcessor& p)
    : AudioProcessorEditor (&p),
      spectrum (p.getAnalysis()),
      detectionPanel (p.getAnalysis(), [&p] { return p.getCurrentGainDipDb(); })
{
    addAndMakeVisible (spectrum);
    addAndMakeVisible (detectionPanel);

    // Mode
    modeBox.addItemList ({ "Ring-out", "Live", "Freeze" }, 1);
    addAndMakeVisible (modeBox);
    modeLabel.setText ("Mode", juce::dontSendNotification);
    modeLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (modeLabel);

    setupSlider (sensitivitySlider, sensitivityLabel, "Sensitivity");
    setupSlider (persistenceSlider, persistenceLabel, "Persistence");
    setupSlider (maxDepthSlider, maxDepthLabel, "Max depth");
    setupSlider (emergencySlider, emergencyLabel, "Emergency depth");
    setupSlider (widthSlider, widthLabel, "Width (Q)");
    setupSlider (releaseSlider, releaseLabel, "Release (Live)");

    addAndMakeVisible (gainDipToggle);
    gainDipLabel.setText ("Safety", juce::dontSendNotification);
    gainDipLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (gainDipLabel);

    modeBox.setTooltip ("Ring-out: fast, notches are locked. Live: cautious, notches float and release. "
                        "Freeze: no new notches, nothing changes.");
    sensitivitySlider.setTooltip ("How easily a peak counts as feedback. Higher = catches it sooner, more risk of notching music.");
    persistenceSlider.setTooltip ("How long a peak must last before it counts as feedback (normal path).");
    maxDepthSlider.setTooltip ("Deepest a notch normally goes.");
    emergencySlider.setTooltip ("Strong feedback only: how deep a notch may go while a howl is running away or still "
                                "growing at Max depth. Relaxes back to Max depth a few seconds after the howl stops. "
                                "Set it to the same value as Max depth to disable.");
    widthSlider.setTooltip ("Notch width as Q. Higher = narrower = less effect on the music.");
    releaseSlider.setTooltip ("Live mode: how long a floating notch takes to fade away after the feedback is gone.");
    gainDipToggle.setTooltip ("Last resort, off by default: while a runaway howl is being fought, turn the whole "
                              "signal down by up to 6 dB, then bring it back over ~1.5 s.");

    clearFloatingButton.onClick = [&p] { p.getAnalysis().requestClearFloating(); };
    clearAllButton.onClick      = [&p] { p.getAnalysis().requestClearAll(); };
    clearFloatingButton.setTooltip ("Remove all floating (unlocked) notches. Locked notches stay.");
    clearAllButton.setTooltip ("Remove every notch, including locked ring-out notches.");
    clearAllButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff5d2a2a));
    addAndMakeVisible (clearFloatingButton);
    addAndMakeVisible (clearAllButton);

    auto& params = p.getParameters();
    modeAttachment        = std::make_unique<APVTS::ComboBoxAttachment> (params, ParamIDs::mode, modeBox);
    sensitivityAttachment = std::make_unique<APVTS::SliderAttachment> (params, ParamIDs::sensitivity, sensitivitySlider);
    persistenceAttachment = std::make_unique<APVTS::SliderAttachment> (params, ParamIDs::persistence, persistenceSlider);
    maxDepthAttachment    = std::make_unique<APVTS::SliderAttachment> (params, ParamIDs::maxDepth, maxDepthSlider);
    emergencyAttachment   = std::make_unique<APVTS::SliderAttachment> (params, ParamIDs::emergencyDepth, emergencySlider);
    gainDipAttachment     = std::make_unique<APVTS::ButtonAttachment> (params, ParamIDs::gainDip, gainDipToggle);
    widthAttachment       = std::make_unique<APVTS::SliderAttachment> (params, ParamIDs::width, widthSlider);
    releaseAttachment     = std::make_unique<APVTS::SliderAttachment> (params, ParamIDs::release, releaseSlider);

    sensitivitySlider.setTextValueSuffix (" %");
    persistenceSlider.setTextValueSuffix (" ms");
    maxDepthSlider.setTextValueSuffix (" dB");
    emergencySlider.setTextValueSuffix (" dB");
    releaseSlider.setTextValueSuffix (" s");

    setSize (1220, 620);
}

void FeedbackFinderEditor::setupSlider (juce::Slider& s, juce::Label& l, const juce::String& name)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
    addAndMakeVisible (s);

    l.setText (name, juce::dontSendNotification);
    l.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (l);
}

void FeedbackFinderEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1e2227));

    auto header = getLocalBounds().removeFromTop (headerHeight).reduced (12, 0);

    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    g.drawText ("Feedback Finder", header, juce::Justification::centredLeft);

    g.setColour (juce::Colours::grey);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText ("v" JucePlugin_VersionString "  |  automatic feedback suppression", header,
                juce::Justification::centredRight);
}

void FeedbackFinderEditor::resized()
{
    auto area = getLocalBounds();
    area.removeFromTop (headerHeight);

    // Controls row
    auto controls = area.removeFromTop (controlsHeight).reduced (12, 6);
    auto placeControl = [&] (juce::Component& c, juce::Label& l, int width)
    {
        auto col = controls.removeFromLeft (width);
        l.setBounds (col.removeFromTop (20));
        c.setBounds (col.reduced (4, 2));
        controls.removeFromLeft (10);
    };
    placeControl (modeBox, modeLabel, 105);
    placeControl (sensitivitySlider, sensitivityLabel, 150);
    placeControl (persistenceSlider, persistenceLabel, 150);
    placeControl (maxDepthSlider, maxDepthLabel, 150);
    placeControl (emergencySlider, emergencyLabel, 150);
    placeControl (widthSlider, widthLabel, 150);
    placeControl (releaseSlider, releaseLabel, 150);
    placeControl (gainDipToggle, gainDipLabel, 95);

    // Detection panel + buttons on the right, spectrum fills the rest
    area = area.reduced (8, 0).withTrimmedBottom (8);
    auto side = area.removeFromRight (sidePanelWidth);
    clearAllButton.setBounds (side.removeFromBottom (28));
    side.removeFromBottom (6);
    clearFloatingButton.setBounds (side.removeFromBottom (28));
    side.removeFromBottom (6);
    detectionPanel.setBounds (side);
    area.removeFromRight (8);
    spectrum.setBounds (area);
}
