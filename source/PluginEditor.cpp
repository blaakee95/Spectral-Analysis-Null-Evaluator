#include "PluginEditor.h"

namespace sane
{
SaneAudioProcessorEditor::SaneAudioProcessorEditor (SaneAudioProcessor& p)
    : AudioProcessorEditor (&p)
{
    setSize (480, 300);
}

void SaneAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (20.0f));
    g.drawFittedText ("SANE\nSpectral Analysis Null Effector", getLocalBounds(), juce::Justification::centred, 2);
}

void SaneAudioProcessorEditor::resized() {}
} // namespace sane
