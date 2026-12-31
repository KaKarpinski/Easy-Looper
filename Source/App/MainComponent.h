#pragma once

#include "LooperPanel.h"

class MainComponent final : public juce::Component,
                            private juce::AudioIODeviceCallback
{
public:
    explicit MainComponent (bool openDevices = true);
    ~MainComponent() override;

    void resized() override { panel_.setBounds (getLocalBounds()); }

private:
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void loadSettings();
    void saveSettings();
    void showAudioSettings();
    juce::String audioStatus();

    LooperCore core_;
    juce::ApplicationProperties properties_;
    juce::AudioDeviceManager devices_;
    juce::AudioBuffer<float> work_;
    LooperPanel panel_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
