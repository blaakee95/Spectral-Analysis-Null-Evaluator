#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace sane
{
SaneAudioProcessor::SaneAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Stems", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Reference", juce::AudioChannelSet::stereo(), true))
{
}

void SaneAudioProcessor::prepareToPlay (double, int) {}

void SaneAudioProcessor::releaseResources() {}

bool SaneAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainIn  = layouts.getMainInputChannelSet();
    const auto mainOut = layouts.getMainOutputChannelSet();

    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    if (mainIn != mainOut)
        return false;

    // The reference sidechain may be disabled, or must match the main layout.
    const auto reference = layouts.getChannelSet (true, 1);
    return reference.isDisabled() || reference == mainIn;
}

void SaneAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    // Clear any output channels that have no matching input (standard JUCE guard).
    for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    // Main bus passes through untouched. Analysis of the stem sum
    // (getBusBuffer (buffer, true, 0)) against the reference
    // (getBusBuffer (buffer, true, 1)) goes here.
}

juce::AudioProcessorEditor* SaneAudioProcessor::createEditor()
{
    return new SaneAudioProcessorEditor (*this);
}

void SaneAudioProcessor::getStateInformation (juce::MemoryBlock&) {}

void SaneAudioProcessor::setStateInformation (const void*, int) {}
} // namespace sane

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new sane::SaneAudioProcessor();
}
