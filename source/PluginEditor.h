#pragma once

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace sane
{
class SaneAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit SaneAudioProcessorEditor (SaneAudioProcessor&);
    ~SaneAudioProcessorEditor() override = default;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SaneAudioProcessorEditor)
};
} // namespace sane
