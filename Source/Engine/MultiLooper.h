#pragma once

#include "LoopRender.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

// Cztery niezależne kanały (stereo) na wspólnym zegarze.
// Tryb Click: jednostką jest takt metronomu. Tryb Free: jednostką jest długość pierwszego loopa.
class MultiLooper
{
public:
    static constexpr int kNumTracks = 4;
    static constexpr double kMaxStretchedSeconds = 400.0; // 60 s nagrane w 240 BPM i zwolnione do 40 BPM

    static constexpr float kMaxTrackLevel = 2.0f; // +6 dB

    enum class State : int { Empty, Armed, Recording, Closing, Playing, Stopping, Starting, Stopped };

    struct Settings
    {
        std::atomic<bool> freeMode { false };
        std::atomic<double> bpm { 100.0 };
        std::atomic<int> beatsPerBar { 4 };
        std::atomic<int> beatUnit { 4 };         // mianownik metrum
        std::atomic<bool> clickOn { true };
        std::atomic<float> clickLevel { 0.4f };
        std::atomic<float> loopLevel { 1.0f };
        std::atomic<bool> monitor { false };
        std::atomic<int> latencySamples { 0 }; // wejście + wyjście
        std::atomic<bool> limitOutput { true };
        std::array<std::atomic<float>, kNumTracks> trackLevels { 1.0f, 1.0f, 1.0f, 1.0f }; // do kMaxTrackLevel
        std::atomic<bool> tape { false };      // zmiana tempa loopów zmienia też wysokość dźwięku
    };

    Settings settings;

    void prepare (double sampleRate, double maxSeconds = 60.0);

    // Zmiana urządzenia audio: zachowuje gotowe loopy, w razie potrzeby przelicza je na nową
    // częstotliwość. Wołać tylko wtedy, gdy process() nie działa. Niedokończone nagrania przepadają
    // wyłącznie przy zmianie częstotliwości.
    void changeSampleRate (double sampleRate);

    void process (const float* inL, const float* inR, float* outL, float* outR, int numSamples) noexcept;
    void process (const float* input, float* output, int numSamples) noexcept { process (input, input, output, output, numSamples); }

    // Tylko w pluginie, przed każdym process(): transport DAW na początku bloku.
    // Loopy stają razem z DAW i ruszają od początku okrążenia, gdy DAW rusza.
    void setHost (bool playing, double samplesSinceBar) noexcept;

    // Można wołać z dowolnego wątku.
    void press (int track) noexcept;
    void clear (int track) noexcept;
    void clearAll() noexcept { clearAll_.store (true); }

    // Natychmiast zatrzymuje wszystko, a ponownie wywołane wznawia te same loopy od początku okrążenia.
    // Gdy wszystkie zatrzymano pojedynczo, rusza wszystkie. W trakcie nagrywania nic nie robi.
    void toggleAll() noexcept { toggles_.fetch_add (1); }

    using Signature = std::array<unsigned, kNumTracks>;

    // Zmiana tempa gotowych loopów, zawsze liczona od oryginalnych nagrań. Tylko w trybie metronomu.
    // renderTempo() liczy długo i wołać je z wątku GUI, muzyka może w tym czasie grać.
    // applyTempo() podmienia dźwięk, gdy process() nie działa; false = kanały zmieniły się w trakcie liczenia.
    struct TempoChange
    {
        double bpm = 0.0, sampleRate = 0.0;
        bool tape = false;
        std::int64_t unit = 0; // 0 = zmiana niemożliwa
        std::array<std::vector<Frame>, kNumTracks> audio;
        Signature signature {};
    };
    bool canChangeTempo() const noexcept; // są gotowe loopy i nic się nie nagrywa
    bool isTempoChanged() const noexcept; // któryś loop gra w innym tempie, niż go nagrano; wątek GUI
    TempoChange renderTempo (double bpm, bool tape) const;
    bool applyTempo (TempoChange);
    void duck (bool shouldBeSilent) noexcept { duck_.store (shouldBeSilent); } // płynne ściszenie przed podmianą

    struct ExportedTrack
    {
        std::vector<Frame> audio; // puste = kanał bez gotowego loopa
        double sampleRate = 0.0;
        int units = 0;            // długość w taktach (Free: w długościach pierwszego loopa)
        bool playing = false;
        std::vector<Frame> original; // nagranie sprzed zmiany tempa; puste = tempo się nie zmieniło
        double originalRate = 0.0;
    };

    // Kopie gotowych loopów w najlepszej dostępnej jakości, obrócone do początku najdłuższego z nich:
    // ułożone razem od zera i zapętlone brzmią tak jak w looperze. Wołać z wątku GUI.
    std::array<ExportedTrack, kNumTracks> exportTracks() const;
    bool hasFinishedLoop() const noexcept;

    // Zmienia się, gdy przybędzie lub zniknie gotowy loop albo zmieni się jego tempo; stop/start jej nie zmienia.
    Signature contentSignature() const noexcept;

    // Zastępuje wszystkie kanały zapisaną sesją; bierze settings (tryb, tempo, metrum).
    // Kanały z playing = true ruszają od razu albo, przy startNow = false, razem z DAW.
    // Wołać tylko wtedy, gdy process() nie działa.
    void importTracks (const std::array<ExportedTrack, kNumTracks>& tracks, bool startNow = true);

    // Tempo i metrum, w których nagrano obecne loopy (ustawienia mogły się już zmienić w DAW).
    struct Grid { bool free = false; double bpm = 0.0; int beats = 4, beatUnit = 4; };
    Grid getGrid() const noexcept { return { free_.load(), gridBpm_.load(), beats_.load(), gridBeatUnit_.load() }; }

    State getState (int track) const noexcept { return tracks_[(size_t) track].state.load(); }
    float getProgress (int track) const noexcept { return tracks_[(size_t) track].progress.load(); }
    int getLength (int track) const noexcept { return tracks_[(size_t) track].length.load(); }
    double getUnits (int track) const noexcept;
    bool isRecording() const noexcept; // także czekanie na takt i domykanie
    bool isRunning() const noexcept { return running_.load(); }
    bool isHeld (int track) const noexcept { return tracks_[(size_t) track].held.load(); } // czeka na start DAW lub toggleAll()
    int getBeat() const noexcept { return paused_.load() ? 0 : beat_.load(); } // 0 = stoi lub pauza, inaczej 1..n
    double getSampleRate() const noexcept { return sampleRate_; }

private:
    using Pos = std::int64_t;
    static constexpr int kRing = 1 << 19;

    struct Track
    {
        std::vector<Frame> data;
        std::vector<Frame> source; // oryginał sprzed zmiany tempa lub częstotliwości, żeby kolejne zmiany nie psuły jakości
        double sourceRate = 0.0;   // 0 = brak oryginału, data jest oryginałem
        std::atomic<State> state { State::Empty };
        std::atomic<float> progress { 0.0f };
        std::atomic<int> length { 0 };
        std::atomic<int> presses { 0 };
        std::atomic<bool> clearRequest { false };

        std::atomic<bool> held { false };
        std::atomic<bool> ready { false };     // nagranie kompletne, data już się nie zmienia
        std::atomic<unsigned> generation { 0 };
        std::atomic<int> startUnits { 0 };     // start względem początku siatki

        Pos start = 0;        // faza odtwarzania
        Pos captureStart = 0; // skąd z wejścia pochodzi próbka 0
        Pos end = -1;         // zaplanowany koniec nagrania
        Pos lastPress = -1;
        Pos switchAt = -1;    // kiedy Stopping/Starting wchodzi w życie
        int written = 0;
        bool blended = false;
        float gain = 0.0f;
        float level = 1.0f; // wygładzone trackLevels
    };

    static void keepSource (Track&, double rate);
    void setData (Track&, std::vector<Frame> data, int length);
    void moveToUnit (Pos newUnit) noexcept;
    void handlePress (int index) noexcept;
    void handleToggleAll() noexcept;
    void startTrack (Track&, Pos start, Pos captureOffset) noexcept;
    void finishTrack (Track&) noexcept;
    void clearTrack (Track&) noexcept;
    void stopIfAllEmpty() noexcept;
    bool anyAudible() const noexcept;
    Pos nextLap() const noexcept;
    const Track* longestPlaying() const noexcept;
    double barLength() const noexcept;
    void latchGrid() noexcept;
    void shiftAll (Pos distance) noexcept;
    void hostStarted() noexcept;
    void hostStopped() noexcept;
    void followHost() noexcept;
    Pos quantise (Pos position, Pos grace) const noexcept;
    void capture (Track&) noexcept;
    float metronome() noexcept;

    double sampleRate_ = 48000.0;
    double maxSeconds_ = 60.0;
    int maxLength_ = 0;
    int fade_ = 0;
    std::array<Track, kNumTracks> tracks_;
    std::vector<Frame> ring_;

    Pos now_ = 0;
    Pos origin_ = 0;
    std::atomic<Pos> unit_ { 0 };
    std::atomic<bool> free_ { false };
    std::atomic<int> beats_ { 4 }, gridBeatUnit_ { 4 };
    std::atomic<double> gridBpm_ { 0.0 };

    bool hostPlaying_ = false;
    Pos hostSinceBar_ = 0;
    Pos hostError_ = 0;
    int hostErrorBlocks_ = 0;
    std::atomic<bool> running_ { false };
    std::atomic<bool> clearAll_ { false };
    std::atomic<int> toggles_ { 0 };
    std::atomic<int> beat_ { 0 };
    std::atomic<bool> paused_ { false }; // wszystko zatrzymane naraz: spacją albo przez DAW
    std::atomic<bool> duck_ { false };
    float duckGain_ = 1.0f;

    int clickAge_ = 1 << 30;
    bool clickAccent_ = false;
    Pos lastBeat_ = -1000000;
};
