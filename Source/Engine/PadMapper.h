#pragma once

#include <array>
#include <optional>

// Zamienia surowe komunikaty MIDI na naciśnięcia padów A–D.
class PadMapper
{
public:
    static constexpr int kNumPads = 4;

    struct Binding
    {
        int status = 0xB0, number = 1, value = 0;
        bool operator== (const Binding&) const = default;
    };

    struct Pad
    {
        Binding binding;
        bool sendsRelease = false; // pedał wysyła ten sam komunikat także przy puszczeniu
        bool down = false;
        double lastMs = -1.0e12;
    };

    PadMapper()
    {
        // Zmierzone na Chocolate: CC 1, wartości 1–4; A nadaje przy naciśnięciu i puszczeniu.
        for (int i = 0; i < kNumPads; ++i)
            pads[(size_t) i].binding = { 0xB0, 1, i + 1 };
        pads[0].sendsRelease = true;
    }

    void learn (int pad) { learning = pad; }

    std::optional<int> process (int status, int number, int value, double nowMs)
    {
        const int kind = status & 0xF0;

        if (kind != 0x90 && kind != 0xB0 && kind != 0xC0)
            return {};
        if (kind == 0x90 && value == 0)
            return {};
        if (kind != 0xB0)
            value = 0; // siła uderzenia nie rozróżnia padów

        const Binding incoming { status, number, value };

        if (learning >= 0)
        {
            for (auto& pad : pads)
                if (pad.binding == incoming)
                    pad.binding = { 0, 0, 0 };

            auto& pad = pads[(size_t) learning];
            pad.binding = incoming;
            pad.down = true;
            pad.lastMs = nowMs;
            learning = -1;
            return {};
        }

        for (int i = 0; i < kNumPads; ++i)
        {
            auto& pad = pads[(size_t) i];
            if (! (pad.binding == incoming))
                continue;

            // Po 5 s ciszy zakładamy naciśnięcie, więc zgubiony komunikat nie odwraca kolejności na stałe.
            const bool release = pad.sendsRelease && pad.down && nowMs - pad.lastMs < 5000.0;
            pad.down = ! release;
            pad.lastMs = nowMs;
            return release ? std::nullopt : std::optional<int> (i);
        }

        // Tryb "Manufacturer Control": CC 20–23, 127 = naciśnięcie, 0 = puszczenie.
        if (kind == 0xB0 && number >= 20 && number < 20 + kNumPads && value == 127)
            return number - 20;

        return {};
    }

    std::array<Pad, kNumPads> pads;
    int learning = -1;
};
