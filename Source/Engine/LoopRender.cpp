#include "LoopRender.h"

#include <signalsmith-stretch.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace
{
    // Interpolacja sinc z oknem Hanna. Loop jest kołowy, więc szew pozostaje ciągły.
    std::vector<Frame> resampleLoop (const std::vector<Frame>& in, int outLength)
    {
        constexpr int crossings = 16, steps = 512;
        constexpr double pi = 3.14159265358979323846;

        static const std::vector<float> table = []
        {
            std::vector<float> t ((size_t) (crossings * steps + 2), 0.0f);
            for (int i = 0; i < crossings * steps; ++i)
            {
                const double x = (double) i / steps;
                const double sinc = i == 0 ? 1.0 : std::sin (pi * x) / (pi * x);
                t[(size_t) i] = (float) (sinc * (0.5 + 0.5 * std::cos (pi * x / crossings)));
            }
            return t;
        }();

        const auto n = (std::int64_t) in.size();
        const double step = (double) n / outLength;
        const double cutoff = std::min (1.0, 1.0 / step);
        const double reach = crossings / cutoff;
        std::vector<Frame> out ((size_t) outLength);

        for (int i = 0; i < outLength; ++i)
        {
            const double centre = i * step;
            const auto last = (std::int64_t) std::floor (centre + reach);
            double left = 0.0, right = 0.0, weights = 0.0;

            for (auto k = (std::int64_t) std::ceil (centre - reach); k <= last; ++k)
            {
                const double x = std::fabs ((double) k - centre) * cutoff * steps;
                const auto index = (size_t) x;
                if (index >= (size_t) (crossings * steps))
                    continue;
                const double fraction = x - (double) index;
                const double w = table[index] + fraction * (table[index + 1] - table[index]);
                const auto& frame = in[(size_t) (((k % n) + n) % n)];
                left += w * frame.l;
                right += w * frame.r;
                weights += w;
            }

            out[(size_t) i] = { (float) (left / weights), (float) (right / weights) };
        }

        return out;
    }

    // Rozciąganie z zachowaniem wysokości (Signalsmith Stretch).
    std::vector<Frame> stretchLoop (const std::vector<Frame>& in, int outLength, double rate)
    {
        signalsmith::stretch::SignalsmithStretch<float> stretch (1); // stałe ziarno: ten sam wynik za każdym razem
        stretch.presetDefault (2, (float) rate);

        // Zapas z obu stron to dalszy ciąg tego samego loopa, więc brzegi nie są wyciszone.
        const auto n = (std::int64_t) in.size();
        const double speed = (double) n / outLength;
        const int margin = 3 * stretch.blockSamples() + (int) std::ceil (stretch.seekLength() / std::min (1.0, speed));
        const auto marginIn = (std::int64_t) std::llround (margin * speed);

        struct Input
        {
            const std::vector<Frame>& loop;
            std::int64_t offset;
            bool right;

            float operator[] (int i) const
            {
                const auto size = (std::int64_t) loop.size();
                const auto& frame = loop[(size_t) (((i - offset) % size + size) % size)];
                return right ? frame.r : frame.l;
            }
        };
        const std::array<Input, 2> input { Input { in, marginIn, false }, Input { in, marginIn, true } };
        std::array<std::vector<float>, 2> output;
        for (auto& channel : output)
            channel.resize ((size_t) (outLength + 2 * margin));

        stretch.exact (input, (int) (n + 2 * marginIn), output, outLength + 2 * margin);

        std::vector<Frame> out ((size_t) outLength);
        const auto at = [&] (int i) { return Frame { output[0][(size_t) (margin + i)], output[1][(size_t) (margin + i)] }; };
        for (int i = 0; i < outLength; ++i)
            out[(size_t) i] = at (i);

        // Dalszy ciąg za końcem przechodzi w początek. Fazy obu fragmentów mogą się różnić,
        // więc zgodność (korelacja) decyduje, jak wyrównać głośność w trakcie przejścia.
        const int fade = std::min ({ (int) (rate * 0.02), outLength, margin });
        double cross = 0.0, headPower = 1.0e-12, tailPower = 1.0e-12;
        for (int i = 0; i < fade; ++i)
        {
            const auto head = at (i), tail = at (outLength + i);
            cross += head.l * tail.l + head.r * tail.r;
            headPower += head.l * head.l + head.r * head.r;
            tailPower += tail.l * tail.l + tail.r * tail.r;
        }
        const double match = std::clamp (cross / std::sqrt (headPower * tailPower), -0.5, 1.0);
        for (int i = 0; i < fade; ++i)
        {
            const double a = (double) i / fade, b = 1.0 - a;
            const double gain = 1.0 / std::sqrt (a * a + b * b + 2.0 * a * b * match);
            out[(size_t) i] = at (i) * (float) (a * gain) + at (outLength + i) * (float) (b * gain);
        }

        return out;
    }
}

bool isStretched (size_t sourceLength, double sourceRate, int length, double rate) noexcept
{
    const double original = (double) sourceLength / sourceRate;
    return std::fabs (length / rate - original) > 0.001 * original;
}

std::vector<Frame> renderLoop (const std::vector<Frame>& source, double sourceRate, int length, double rate, bool tape)
{
    const bool sameRate = std::fabs (rate - sourceRate) < 0.5;

    if (sameRate && length == (int) source.size())
        return source;

    if (tape || ! isStretched (source.size(), sourceRate, length, rate))
        return resampleLoop (source, length);

    if (sameRate)
        return stretchLoop (source, length, rate);

    const auto natural = std::max<std::int64_t> (1, std::llround ((double) source.size() * rate / sourceRate));
    return stretchLoop (resampleLoop (source, (int) natural), length, rate);
}
