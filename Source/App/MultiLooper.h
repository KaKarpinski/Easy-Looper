#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

// Cztery niezależne kanały (mono) na wspólnym zegarze.
// Tryb Click: jednostką jest takt metronomu. Tryb Free: jednostką jest długość pierwszego loopa.
class MultiLooper
{
public:
    static constexpr int kNumTracks = 4;

    enum class State : int { Empty, Armed, Recording, Closing, Playing, Stopping, Starting, Stopped };

    struct Settings
    {
        std::atomic<bool> freeMode { false };
        std::atomic<double> bpm { 100.0 };
        std::atomic<int> beatsPerBar { 4 };
        std::atomic<bool> clickOn { true };
        std::atomic<float> clickLevel { 0.4f };
        std::atomic<float> loopLevel { 1.0f };
        std::atomic<bool> monitor { false };
        std::atomic<int> latencySamples { 0 }; // wejście + wyjście
    };

    Settings settings;

    void prepare (double sampleRate, double maxSeconds = 60.0);

    // Zmiana urządzenia audio: zachowuje gotowe loopy, w razie potrzeby przelicza je na nową
    // częstotliwość. Wołać tylko wtedy, gdy process() nie działa. Niedokończone nagrania przepadają
    // wyłącznie przy zmianie częstotliwości.
    void changeSampleRate (double sampleRate);

    void process (const float* input, float* output, int numSamples) noexcept;

    // Można wołać z dowolnego wątku.
    void press (int track) noexcept;
    void clear (int track) noexcept;
    void clearAll() noexcept { clearAll_.store (true); }

    struct ExportedTrack
    {
        std::vector<float> audio; // puste = kanał bez gotowego loopa
        double sampleRate = 0.0;
        int units = 0;            // długość w taktach (Free: w długościach pierwszego loopa)
        bool playing = false;
    };

    // Kopie gotowych loopów w najlepszej dostępnej jakości, obrócone do początku najdłuższego z nich:
    // ułożone razem od zera i zapętlone brzmią tak jak w looperze. Wołać z wątku GUI.
    std::array<ExportedTrack, kNumTracks> exportTracks() const;
    bool hasFinishedLoop() const noexcept;

    // Zmienia się, gdy przybędzie lub zniknie gotowy loop; stop/start jej nie zmienia.
    using Signature = std::array<unsigned, kNumTracks>;
    Signature contentSignature() const noexcept;

    // Zastępuje wszystkie kanały zapisaną sesją; bierze settings (tryb, tempo, metrum).
    // Kanały z playing = true ruszają od razu. Wołać tylko wtedy, gdy process() nie działa.
    void importTracks (const std::array<ExportedTrack, kNumTracks>& tracks);

    State getState (int track) const noexcept { return tracks_[(size_t) track].state.load(); }
    float getProgress (int track) const noexcept { return tracks_[(size_t) track].progress.load(); }
    int getLength (int track) const noexcept { return tracks_[(size_t) track].length.load(); }
    double getUnits (int track) const noexcept;
    bool isRunning() const noexcept { return running_.load(); }
    int getBeat() const noexcept { return beat_.load(); } // 0 = stoi, inaczej 1..n
    double getSampleRate() const noexcept { return sampleRate_; }

private:
    using Pos = std::int64_t;
    static constexpr int kRing = 1 << 19;

    struct Track
    {
        std::vector<float> data;
        std::vector<float> source; // oryginał sprzed przeliczenia, żeby kolejne zmiany nie psuły jakości
        double sourceRate = 0.0;   // 0 = brak oryginału, data jest oryginałem
        std::atomic<State> state { State::Empty };
        std::atomic<float> progress { 0.0f };
        std::atomic<int> length { 0 };
        std::atomic<int> presses { 0 };
        std::atomic<bool> clearRequest { false };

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
    };

    void handlePress (int index) noexcept;
    void startTrack (Track&, Pos start, Pos captureOffset) noexcept;
    void finishTrack (Track&) noexcept;
    void clearTrack (Track&) noexcept;
    void stopIfAllEmpty() noexcept;
    bool anyAudible() const noexcept;
    Pos nextLap() const noexcept;
    Pos quantise (Pos position, Pos grace) const noexcept;
    void capture (Track&) noexcept;
    float metronome() noexcept;

    double sampleRate_ = 48000.0;
    double maxSeconds_ = 60.0;
    int maxLength_ = 0;
    int fade_ = 0;
    std::array<Track, kNumTracks> tracks_;
    std::vector<float> ring_;

    Pos now_ = 0;
    Pos origin_ = 0;
    std::atomic<Pos> unit_ { 0 };
    bool free_ = false;
    int beats_ = 4;
    std::atomic<bool> running_ { false };
    std::atomic<bool> clearAll_ { false };
    std::atomic<int> beat_ { 0 };

    int clickAge_ = 1 << 30;
    bool clickAccent_ = false;
    Pos lastBeat_ = -1000000;
};
