#pragma once

#include "LooperCore.h"

class PadComponent final : public juce::Component
{
public:
    PadComponent (MultiLooper& looper, int index, bool hosted) : looper_ (looper), index_ (index), hosted_ (hosted) {}

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { looper_.press (index_); }

private:
    MultiLooper& looper_;
    int index_;
    bool hosted_;
};

// Okno loopera. Stan trzyma LooperCore, więc okno pluginu można zamykać bez skutków dla loopów.
class LooperPanel final : public juce::Component,
                          private juce::Timer
{
public:
    struct Options
    {
        bool hosted = false; // plugin: tempo i audio należą do DAW
        std::function<juce::String()> audioStatus;
        std::function<void()> showAudioSettings;
    };

    LooperPanel (LooperCore&, Options);

    std::atomic<float> inputPeak { 0.0f };

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void refresh();

private:
    void timerCallback() override { refresh(); }
    void saveAndReport();
    void chooseSession();
    void requestTempo (double bpm, bool tape);
    void applyPendingTempo();

    LooperCore& core_;
    Options options_;
    float meter_ = 0.0f;
    bool spaceDown_ = false;

    struct PendingTempo { double bpm; bool tape; juce::uint32 due; };
    std::optional<PendingTempo> pendingTempo_; // czeka, aż suwak się zatrzyma

    juce::OwnedArray<PadComponent> pads_;
    juce::OwnedArray<juce::Slider> trackLevels_;
    juce::OwnedArray<juce::TextButton> learnButtons_;
    juce::OwnedArray<juce::ToggleButton> releaseToggles_;

    juce::ComboBox mode_, beats_;
    juce::Slider bpm_, clickLevel_, loopLevel_, latency_;
    juce::Label bpmLabel_, clickLabel_, loopLabel_, latencyLabel_, audioLabel_, midiLabel_, messageLabel_, versionLabel_;
    juce::ToggleButton click_ { "Metronom (M)" }, monitor_ { juce::String::fromUTF8 ("Odsłuch wejścia") },
                       stereo_ { juce::String::fromUTF8 ("Wejście stereo") },
                       tape_ { juce::String::fromUTF8 ("Tempo jak taśma") };
    juce::TextButton clearAll_ { juce::String::fromUTF8 ("Wyczyść wszystko") }, audio_ { "Ustawienia audio" },
                     save_ { "Zapisz loopy" }, open_ { juce::String::fromUTF8 ("Otwórz…") },
                     showSaved_ { juce::String::fromUTF8 ("Pokaż pliki") };
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::Rectangle<int> beatArea_, meterArea_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooperPanel)
};
