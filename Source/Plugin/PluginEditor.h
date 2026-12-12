#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Plugin/PluginProcessor.h"
#include "Plugin/SpectrumDisplay.h"
#include "Plugin/DetectionPanel.h"

// The plugin window. Runs on the GUI thread, never on the audio thread.
class FeedbackFinderEditor : public juce::AudioProcessorEditor
{
public:
    explicit FeedbackFinderEditor (FeedbackFinderProcessor&);
    ~FeedbackFinderEditor() override = default;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using APVTS = juce::AudioProcessorValueTreeState;

    void setupSlider (juce::Slider& s, juce::Label& l, const juce::String& name);

    FeedbackFinderProcessor& audioProcessor;

    SpectrumDisplay spectrum;
    DetectionPanel detectionPanel;

    juce::ComboBox modeBox;
    juce::Label modeLabel;
    juce::Slider sensitivitySlider, persistenceSlider, maxDepthSlider, emergencySlider, widthSlider, releaseSlider;
    juce::Label sensitivityLabel, persistenceLabel, maxDepthLabel, emergencyLabel, widthLabel, releaseLabel;

    juce::ToggleButton gainDipToggle { "Gain dip" };
    juce::Label gainDipLabel;

    juce::TextButton clearFloatingButton { "Clear floating notches" };
    juce::TextButton clearAllButton { "Clear all notches" };

    juce::TooltipWindow tooltipWindow { this, 600 };

    std::unique_ptr<APVTS::ComboBoxAttachment> modeAttachment;
    std::unique_ptr<APVTS::SliderAttachment> sensitivityAttachment, persistenceAttachment,
                                             maxDepthAttachment, emergencyAttachment, widthAttachment, releaseAttachment;
    std::unique_ptr<APVTS::ButtonAttachment> gainDipAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FeedbackFinderEditor)
};
