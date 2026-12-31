#pragma once

#include "LooperPanel.h"

// Efekt na końcu ścieżki miksera: loopy nagrywają się z brzmieniem ustawionym przed nim.
class LooperProcessor final : public juce::AudioProcessor
{
public:
    LooperProcessor();
    ~LooperProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Easy Looper"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    // Loopy grają także przy ciszy na wejściu, więc host nie może uśpić pluginu.
    double getTailLengthSeconds() const override { return std::numeric_limits<double>::infinity(); }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::String status() const;
    void saveHardware();

    LooperCore core;
    std::atomic<float> inputPeak { 0.0f };

private:
    void readTransport();

    juce::ApplicationProperties properties_;
    std::atomic<bool> hostTempo_ { false }, hostPlaying_ { false };

    // Host pyta o stan często, a kodowanie audio trwa: trzymamy ostatni wynik.
    juce::CriticalSection stateLock_;
    juce::MemoryBlock cachedAudio_[MultiLooper::kNumTracks];
    MultiLooper::Signature cachedSignature_ {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooperProcessor)
};
