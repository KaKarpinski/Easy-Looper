#pragma once

#include <vector>

struct Frame
{
    float l = 0.0f, r = 0.0f;

    Frame operator+ (Frame o) const noexcept { return { l + o.l, r + o.r }; }
    Frame operator* (float g) const noexcept { return { l * g, r * g }; }
    bool operator== (const Frame&) const = default;
};

// Czy loop trwa inaczej niż jego oryginał (różnice do 0,1% to tylko zaokrąglenia siatki).
bool isStretched (size_t sourceLength, double sourceRate, int length, double rate) noexcept;

// Dopasowuje oryginał loopa do nowej długości i częstotliwości. Loop jest kołowy: szew zostaje ciągły.
// tape = false zachowuje wysokość dźwięku, tape = true zmienia ją razem z tempem.
// Alokuje i liczy długo, więc nie wołać z wątku audio.
std::vector<Frame> renderLoop (const std::vector<Frame>& source, double sourceRate,
                               int length, double rate, bool tape);
