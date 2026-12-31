#pragma once

#include "MultiLooper.h"
#include "PadMapper.h"

#include <juce_audio_utils/juce_audio_utils.h>

class PadComponent final : public juce::Component
{
public:
    PadComponent (MultiLooper& looper, int index) : looper_ (looper), index_ (index) {}

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { looper_.press (index_); }

private:
    MultiLooper& looper_;
    int index_;
};

class MainComponent final : public juce::Component,
                            private juce::AudioIODeviceCallback,
                            private juce::MidiInputCallback,
                            private juce::Timer
{
public:
    explicit MainComponent (bool openDevices = true);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void timerCallback() override;

    void refreshMidiInputs();
    void updateLatency();
    void loadSettings();
    void saveSettings();
    void showAudioSettings();
    bool saveLoops (const juce::File& parent);
    void saveAndReport();
    void updateSaveButton();
    void chooseSession();
    juce::String openLoops (const juce::File& folder); // pusty = sukces, inaczej opis błędu
    static juce::File sessionsFolder();

    MultiLooper looper_;
    PadMapper mapper_;
    juce::CriticalSection mapperLock_;
    juce::String lastMidi_ { "-" }; // pod mapperLock_

    juce::ApplicationProperties properties_;
    juce::AudioDeviceManager devices_;
    juce::AudioBuffer<float> mono_;
    std::atomic<int> reportedLatency_ { 0 };
    std::atomic<float> inputPeak_ { 0.0f };
    float meter_ = 0.0f;

    std::vector<std::unique_ptr<juce::MidiInput>> midiInputs_;
    int ticks_ = 0;

    juce::OwnedArray<PadComponent> pads_;
    juce::OwnedArray<juce::TextButton> learnButtons_;
    juce::OwnedArray<juce::ToggleButton> releaseToggles_;

    juce::ComboBox mode_, beats_;
    juce::Slider bpm_, clickLevel_, loopLevel_, latency_;
    juce::Label bpmLabel_, clickLabel_, loopLabel_, latencyLabel_, audioLabel_, midiLabel_, saveLabel_;
    juce::ToggleButton click_ { "Metronom (M)" }, monitor_ { juce::String::fromUTF8 ("Odsłuch wejścia") };
    juce::TextButton clearAll_ { juce::String::fromUTF8 ("Wyczyść wszystko") }, audio_ { "Ustawienia audio" },
                     save_ { "Zapisz loopy" }, open_ { juce::String::fromUTF8 ("Otwórz…") }, showSaved_ { juce::String::fromUTF8 ("Pokaż pliki") };
    std::unique_ptr<juce::FileChooser> chooser_;
    MultiLooper::Signature savedSignature_ {}; // to, co jest już na dysku
    juce::Rectangle<int> beatArea_, meterArea_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
