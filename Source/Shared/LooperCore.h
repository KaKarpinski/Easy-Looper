#pragma once

#include "MultiLooper.h"
#include "PadMapper.h"

#include <juce_audio_utils/juce_audio_utils.h>

// Wszystko poza oknem i źródłem audio: silnik, pedał, zapis i otwieranie sesji.
// Wspólne dla samodzielnej aplikacji i pluginu.
class LooperCore final : private juce::MidiInputCallback,
                         private juce::Timer
{
public:
    LooperCore();
    ~LooperCore() override;

    MultiLooper looper;

    std::atomic<double> latencyMs { 0.0 };     // ręczna korekta
    std::atomic<int> reportedLatency { 0 };    // z urządzenia lub szacunek, w próbkach
    std::atomic<bool> stereoInput { false };   // tylko aplikacja
    void updateLatency();

    // Pedał odbieramy prosto z CoreMIDI, także w pluginie.
    void enableMidi() { midiEnabled_ = true; }

    // Droga zapasowa: MIDI z portu DAW. Pomijane, odkąd cokolwiek przyszło bezpośrednio,
    // bo ten sam klik odebrany dwa razy skasowałby kanał.
    void hostMidi (const juce::MidiMessage&);
    juce::StringArray midiNames() const;
    juce::String lastMidi() const;
    PadMapper::Pad getPad (int index) const;
    int learningPad() const;
    void toggleLearn (int index);
    void setSendsRelease (int index, bool);

    // Uruchamia funkcję, gdy process() na pewno nie działa. Ustawia właściciel.
    std::function<void (const std::function<void()>&)> withAudioStopped = [] (const auto& f) { f(); };

    // Przelicza gotowe loopy na nowe tempo. Blokuje wątek GUI na czas liczenia; muzyka gra dalej.
    bool changeTempo (double bpm, bool tape);

    static juce::File sessionsFolder();
    bool saveLoops (const juce::File& parent);
    bool openLoops (const juce::File& folder);
    bool isSaved() const;
    juce::String message; // wynik ostatniego zapisu lub otwarcia

    // Ustawienia sprzętu: wspólne dla wszystkich projektów na danym komputerze.
    void loadHardware (juce::PropertiesFile&);
    void saveHardware (juce::PropertiesFile&) const;
    static juce::PropertiesFile::Options propertiesOptions (const juce::String& name);

private:
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void timerCallback() override;
    void handleMidi (const juce::MidiMessage&);

    PadMapper mapper_;
    juce::CriticalSection lock_;
    juce::String lastMidi_ { "-" };
    std::vector<std::unique_ptr<juce::MidiInput>> inputs_;
    std::atomic<bool> midiEnabled_ { false }, directMidi_ { false };
    using Levels = std::array<float, MultiLooper::kNumTracks>;
    Levels trackLevels() const;
    MultiLooper::Signature savedSignature_ {};
    Levels savedLevels_ {};
};
