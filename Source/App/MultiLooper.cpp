#include "MultiLooper.h"

#include <cmath>

namespace
{
    // Interpolacja sinc z oknem Hanna. Loop jest kołowy, więc szew pozostaje ciągły.
    std::vector<float> resampleLoop (const std::vector<float>& in, int outLength)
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
        std::vector<float> out ((size_t) outLength);

        for (int i = 0; i < outLength; ++i)
        {
            const double centre = i * step;
            const auto last = (std::int64_t) std::floor (centre + reach);
            double sum = 0.0, weights = 0.0;

            for (auto k = (std::int64_t) std::ceil (centre - reach); k <= last; ++k)
            {
                const double x = std::fabs ((double) k - centre) * cutoff * steps;
                const auto index = (size_t) x;
                if (index >= (size_t) (crossings * steps))
                    continue;
                const double fraction = x - (double) index;
                const double w = table[index] + fraction * (table[index + 1] - table[index]);
                sum += w * in[(size_t) (((k % n) + n) % n)];
                weights += w;
            }

            out[(size_t) i] = (float) (sum / weights);
        }

        return out;
    }
}

void MultiLooper::prepare (double sampleRate, double maxSeconds)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxSeconds_ = maxSeconds;
    maxLength_ = (int) (sampleRate_ * maxSeconds);
    fade_ = (int) (sampleRate_ * 0.005);
    ring_.assign ((size_t) kRing, 0.0f);
    now_ = 0;

    for (auto& t : tracks_)
    {
        t.data.assign ((size_t) (maxLength_ + fade_), 0.0f);
        t.presses.store (0);
        t.clearRequest.store (false);
        clearTrack (t);
    }

    clearAll_.store (false);
    stopIfAllEmpty();
}

void MultiLooper::changeSampleRate (double newRate)
{
    if (ring_.empty())
    {
        prepare (newRate, maxSeconds_);
        return;
    }

    if (newRate <= 0.0 || std::fabs (newRate - sampleRate_) < 0.5)
        return;

    const double oldRate = sampleRate_;
    const double ratio = newRate / oldRate;
    const Pos oldUnit = unit_.load();
    const Pos oldOrigin = origin_;
    const Pos newUnit = std::max<Pos> (1, std::llround ((double) oldUnit * ratio));

    sampleRate_ = newRate;
    maxLength_ = (int) (newRate * maxSeconds_);
    fade_ = (int) (newRate * 0.005);
    std::fill (ring_.begin(), ring_.end(), 0.0f);
    origin_ = now_ - std::llround ((double) (now_ - oldOrigin) * ratio);
    lastBeat_ = -1000000;

    // Starty i długości są wielokrotnościami jednostki, więc przeliczamy je w jednostkach:
    // kanały zostają idealnie zsynchronizowane mimo zaokrągleń.
    const auto units = [oldUnit] (Pos samples)
    {
        return std::llround ((double) samples / (double) std::max<Pos> (1, oldUnit));
    };

    for (auto& t : tracks_)
    {
        const auto state = t.state.load();
        const bool finished = state == State::Playing || state == State::Stopping
                           || state == State::Starting || state == State::Stopped;

        if (! finished)
        {
            clearTrack (t);
            t.data.assign ((size_t) (maxLength_ + fade_), 0.0f);
            continue;
        }

        const int oldLength = t.length.load();

        if (t.sourceRate <= 0.0)
        {
            if (t.written < oldLength)
                std::fill (t.data.begin() + t.written, t.data.begin() + oldLength, 0.0f);
            t.source.assign (t.data.begin(), t.data.begin() + oldLength);
            t.sourceRate = oldRate;
        }

        const int newLength = (int) (units (oldLength) * newUnit);
        const bool original = std::fabs (newRate - t.sourceRate) < 0.5 && newLength == (int) t.source.size();
        auto converted = original ? t.source : resampleLoop (t.source, newLength);
        converted.resize ((size_t) (std::max (maxLength_, newLength) + fade_), 0.0f);
        t.data = std::move (converted);

        t.length.store (newLength);
        t.start = origin_ + units (t.start - oldOrigin) * newUnit;
        t.switchAt = origin_ + units (t.switchAt - oldOrigin) * newUnit;
        t.written = newLength;
        t.blended = true;
        t.ready.store (true);
    }

    if (oldUnit > 0)
        unit_.store (newUnit);

    stopIfAllEmpty();
}

void MultiLooper::press (int track) noexcept
{
    if (track >= 0 && track < kNumTracks)
        tracks_[(size_t) track].presses.fetch_add (1);
}

void MultiLooper::clear (int track) noexcept
{
    if (track >= 0 && track < kNumTracks)
        tracks_[(size_t) track].clearRequest.store (true);
}

double MultiLooper::getUnits (int track) const noexcept
{
    const auto unit = unit_.load();
    return unit > 0 ? (double) getLength (track) / (double) unit : 0.0;
}

bool MultiLooper::hasFinishedLoop() const noexcept
{
    return std::any_of (tracks_.begin(), tracks_.end(), [] (const Track& t) { return t.ready.load(); });
}

MultiLooper::Signature MultiLooper::contentSignature() const noexcept
{
    Signature result {};
    for (size_t i = 0; i < tracks_.size(); ++i)
        result[i] = tracks_[i].ready.load() ? tracks_[i].generation.load() : 0u;
    return result;
}

std::array<MultiLooper::ExportedTrack, MultiLooper::kNumTracks> MultiLooper::exportTracks() const
{
    std::array<ExportedTrack, kNumTracks> result;
    std::array<int, kNumTracks> starts {};
    const auto unit = unit_.load();

    if (unit <= 0)
        return result;

    for (size_t i = 0; i < tracks_.size(); ++i)
    {
        const auto& t = tracks_[i];
        const auto generation = t.generation.load();

        if (! t.ready.load())
            continue;

        ExportedTrack e;
        const int length = t.length.load();
        const auto state = t.state.load();
        const bool useSource = t.sourceRate > 0.0;
        const auto& from = useSource ? t.source : t.data;
        e.sampleRate = useSource ? t.sourceRate : sampleRate_;
        e.units = (int) std::llround ((double) length / (double) unit);
        e.playing = state == State::Playing || state == State::Stopping;
        e.audio.assign (from.begin(), useSource ? from.end() : from.begin() + length);
        starts[i] = t.startUnits.load();

        // Kanał wyczyszczony w trakcie kopiowania: kopia może być niespójna.
        if (t.ready.load() && t.generation.load() == generation)
            result[i] = std::move (e);
    }

    int longest = -1;
    for (int i = 0; i < kNumTracks; ++i)
        if (result[(size_t) i].units > (longest < 0 ? 0 : result[(size_t) longest].units))
            longest = i;

    for (size_t i = 0; i < result.size(); ++i)
    {
        auto& e = result[i];
        if (e.units == 0)
            continue;

        const int shift = (((starts[(size_t) longest] - starts[i]) % e.units) + e.units) % e.units;
        const auto samples = std::llround ((double) e.audio.size() * shift / e.units);
        std::rotate (e.audio.begin(), e.audio.begin() + samples, e.audio.end());
    }

    return result;
}

void MultiLooper::importTracks (const std::array<ExportedTrack, kNumTracks>& imported)
{
    if (ring_.empty())
        return;

    clearAll_.store (false);
    for (auto& t : tracks_)
    {
        t.presses.store (0);
        t.clearRequest.store (false);
        clearTrack (t);
    }
    stopIfAllEmpty();

    const auto first = std::find_if (imported.begin(), imported.end(), [] (const ExportedTrack& e) { return e.units > 0; });
    if (first == imported.end())
        return;

    free_ = settings.freeMode.load();
    beats_ = std::clamp (settings.beatsPerBar.load(), 1, 16);
    const double unit = free_
        ? (double) first->audio.size() / first->units * sampleRate_ / first->sampleRate
        : sampleRate_ * 60.0 / std::clamp (settings.bpm.load(), 40.0, 240.0) * beats_;
    unit_.store (std::max<Pos> (1, std::llround (unit)));
    origin_ = now_;
    lastBeat_ = -1000000;

    for (size_t i = 0; i < imported.size(); ++i)
    {
        const auto& e = imported[i];
        if (e.units <= 0 || e.audio.empty())
            continue;

        auto& t = tracks_[i];
        const int length = (int) (e.units * unit_.load());
        const bool exact = length == (int) e.audio.size() && std::fabs (e.sampleRate - sampleRate_) < 0.5;

        auto data = exact ? e.audio : resampleLoop (e.audio, length);
        data.resize ((size_t) (std::max (maxLength_, length) + fade_), 0.0f);
        t.data = std::move (data);
        if (! exact)
            t.source = e.audio;
        t.sourceRate = exact ? 0.0 : e.sampleRate;

        t.start = origin_;
        t.startUnits.store (0);
        t.length.store (length);
        t.written = length;
        t.blended = true;
        t.ready.store (true);
        t.state.store (e.playing ? State::Playing : State::Stopped);
    }

    running_.store (true);
}

void MultiLooper::clearTrack (Track& t) noexcept
{
    t.state.store (State::Empty);
    t.ready.store (false);
    t.generation.fetch_add (1);
    t.progress.store (0.0f);
    t.length.store (0);
    t.end = -1;
    t.lastPress = -1;
    t.switchAt = -1;
    t.sourceRate = 0.0;
    t.written = 0;
    t.blended = false;
    t.gain = 0.0f;
}

void MultiLooper::stopIfAllEmpty() noexcept
{
    for (const auto& t : tracks_)
        if (t.state.load() != State::Empty)
            return;

    running_.store (false);
    unit_.store (0);
    beat_.store (0);
}

bool MultiLooper::anyAudible() const noexcept
{
    return std::any_of (tracks_.begin(), tracks_.end(), [] (const Track& t)
    {
        const auto s = t.state.load();
        return s != State::Empty && s != State::Stopped;
    });
}

// Granica jednostki: poprzednia, jeśli minęła nie dawniej niż grace, inaczej następna.
MultiLooper::Pos MultiLooper::quantise (Pos position, Pos grace) const noexcept
{
    const Pos unit = unit_.load();
    const Pos relative = position - origin_;

    if (relative <= 0)
        return origin_;

    const Pos previous = (relative / unit) * unit;
    return origin_ + (relative - previous <= grace ? previous : previous + unit);
}

// Najbliższy początek okrążenia najdłuższego grającego loopa. Wspólny dla wszystkich kanałów,
// więc przygotowane zmiany wchodzą razem także przy loopach różnej długości.
MultiLooper::Pos MultiLooper::nextLap() const noexcept
{
    const Track* longest = nullptr;

    for (const auto& t : tracks_)
    {
        const auto s = t.state.load();
        if ((s == State::Playing || s == State::Stopping)
            && (longest == nullptr || t.length.load() > longest->length.load()))
            longest = &t;
    }

    if (longest != nullptr)
    {
        const Pos length = longest->length.load();
        Pos position = (now_ - longest->start) % length;
        if (position < 0)
            position += length;
        return now_ + length - position;
    }

    for (const auto& t : tracks_)
        if (t.state.load() == State::Starting)
            return t.switchAt;

    return quantise (now_, 0); // nic nie gra, ale coś się nagrywa
}

void MultiLooper::startTrack (Track& t, Pos start, Pos captureOffset) noexcept
{
    t.ready.store (false);
    t.generation.fetch_add (1);
    t.start = start;
    t.captureStart = start + captureOffset;
    t.end = -1;
    t.written = 0;
    t.blended = false;
    t.gain = 0.0f;
    t.length.store (0);
    t.state.store (start > now_ ? State::Armed : State::Recording);
}

void MultiLooper::finishTrack (Track& t) noexcept
{
    const Pos unit = unit_.load();

    if (unit == 0) // pierwszy loop w trybie Free ustala jednostkę
    {
        t.end = now_;
        unit_.store (std::max<Pos> (1, t.end - t.start));
        origin_ = t.start;
    }
    else
    {
        const Pos grace = free_ ? (Pos) (0.3 * sampleRate_) : unit / beats_;
        t.end = std::max (t.start + unit, quantise (now_, grace));
        t.end = std::min (t.end, t.start + (maxLength_ / unit) * unit);
    }

    t.length.store ((int) (t.end - t.start));
    t.startUnits.store ((int) ((t.start - origin_) / unit_.load()));
    t.state.store (State::Closing);
}

void MultiLooper::handlePress (int index) noexcept
{
    auto& t = tracks_[(size_t) index];
    const auto state = t.state.load();
    const Pos doubleTap = (Pos) (0.35 * sampleRate_);

    if (state != State::Empty && t.lastPress >= 0 && now_ - t.lastPress <= doubleTap)
    {
        clearTrack (t);
        stopIfAllEmpty();
        return;
    }

    switch (state)
    {
        case State::Empty:
        {
            const int latency = settings.latencySamples.load();

            if (! running_.load())
            {
                free_ = settings.freeMode.load();
                beats_ = std::clamp (settings.beatsPerBar.load(), 1, 16);
                running_.store (true);
                lastBeat_ = -1000000;

                if (free_)
                {
                    unit_.store (0);
                    origin_ = now_;
                    // Pedał przez BT dociera później niż dźwięk, więc bierzemy 20 ms wstecz.
                    startTrack (t, now_, -(Pos) (0.02 * sampleRate_));
                }
                else
                {
                    const double beat = sampleRate_ * 60.0 / std::clamp (settings.bpm.load(), 40.0, 240.0);
                    unit_.store ((Pos) std::llround (beat * beats_));
                    origin_ = now_ + unit_.load(); // takt odliczania
                    startTrack (t, origin_, latency);
                }
            }
            else
            {
                if (unit_.load() == 0) // Free: B zamyka A i od razu nagrywa dalej
                    for (auto& other : tracks_)
                        if (other.state.load() == State::Recording)
                            finishTrack (other);

                const Pos unit = unit_.load();
                const Pos grace = free_ ? (Pos) (0.3 * sampleRate_) : unit / beats_ / 2;
                startTrack (t, quantise (now_, grace), latency);
            }
            break;
        }

        case State::Recording:
            finishTrack (t);
            break;

        case State::Playing:
            t.switchAt = nextLap();
            t.state.store (State::Stopping);
            break;

        // Ponowne kliknięcie przed końcem okrążenia odwołuje zmianę.
        case State::Stopping:
            t.state.store (State::Playing);
            break;

        case State::Starting:
            t.state.store (State::Stopped);
            break;

        case State::Stopped:
            if (! anyAudible()) // cisza: ruszamy od początku tego loopa, zachowując relacje kanałów
            {
                const Pos shift = now_ - t.start;
                origin_ += shift;
                for (auto& other : tracks_)
                    other.start += shift;
                lastBeat_ = -1000000;
                t.state.store (State::Playing);
            }
            else
            {
                t.switchAt = nextLap();
                t.state.store (State::Starting);
            }
            break;

        case State::Armed:
        case State::Closing:
            break;
    }

    t.lastPress = now_;
}

void MultiLooper::capture (Track& t) noexcept
{
    const auto state = t.state.load();

    if (state == State::Empty || t.blended)
        return;

    const int length = t.length.load();
    const int limit = (length > 0 ? length : maxLength_) + fade_;

    while (t.written < limit && t.captureStart + t.written <= now_)
    {
        const Pos source = t.captureStart + t.written;
        t.data[(size_t) t.written] = source >= 0 ? ring_[(size_t) (source & (kRing - 1))] : 0.0f;
        ++t.written;
    }

    // Ogon nagrany tuż za końcem przechodzi płynnie w początek, więc na szwie nie ma trzasku.
    if (length > 0 && t.written >= length + fade_)
    {
        const int n = std::min (fade_, length);
        for (int i = 0; i < n; ++i)
        {
            const float in = (float) i / (float) n;
            t.data[(size_t) i] = t.data[(size_t) i] * in + t.data[(size_t) (length + i)] * (1.0f - in);
        }
        t.blended = true;
        t.ready.store (true);
    }
}

float MultiLooper::metronome() noexcept
{
    const Pos unit = unit_.load();

    if (! running_.load() || free_ || unit == 0)
        return 0.0f;

    const Pos relative = now_ - origin_ + unit; // nieujemne także podczas odliczania
    const Pos bar = relative / unit;
    const Pos beatInBar = std::min<Pos> (beats_ - 1, ((relative - bar * unit) * beats_) / unit);
    const Pos beat = bar * beats_ + beatInBar;

    if (beat != lastBeat_)
    {
        lastBeat_ = beat;
        clickAge_ = 0;
        clickAccent_ = beatInBar == 0;
        beat_.store ((int) beatInBar + 1);
    }

    const bool countIn = now_ < origin_;
    const double seconds = clickAge_ / sampleRate_;

    if (clickAge_ < (1 << 30))
        ++clickAge_;

    if (seconds > 0.05 || ! anyAudible() || ! (countIn || settings.clickOn.load()))
        return 0.0f;

    const double frequency = clickAccent_ ? 1760.0 : 1100.0;
    return settings.clickLevel.load()
         * (float) (std::sin (6.283185307179586 * frequency * seconds) * std::exp (-seconds * 90.0));
}

void MultiLooper::process (const float* input, float* output, int numSamples) noexcept
{
    if (ring_.empty())
    {
        std::fill_n (output, numSamples, 0.0f);
        return;
    }

    if (clearAll_.exchange (false))
    {
        for (auto& t : tracks_)
            clearTrack (t);
        stopIfAllEmpty();
    }

    for (int i = 0; i < kNumTracks; ++i)
    {
        auto& t = tracks_[(size_t) i];

        if (t.clearRequest.exchange (false))
        {
            clearTrack (t);
            stopIfAllEmpty();
        }

        for (int n = t.presses.exchange (0); n > 0; --n)
            handlePress (i);
    }

    const float ramp = 1.0f / (float) std::max (1, fade_);
    const float loopLevel = settings.loopLevel.load();
    const bool monitor = settings.monitor.load();

    for (int s = 0; s < numSamples; ++s)
    {
        const float in = input != nullptr ? input[s] : 0.0f;
        ring_[(size_t) (now_ & (kRing - 1))] = in;

        float mix = 0.0f;

        for (auto& t : tracks_)
        {
            auto state = t.state.load (std::memory_order_relaxed);

            if (state == State::Empty)
                continue;

            if (state == State::Armed && now_ >= t.start)
                t.state.store (state = State::Recording);

            // Skończyło się miejsce: zamknij na ostatniej pełnej jednostce.
            if (state == State::Recording)
            {
                const Pos unit = unit_.load (std::memory_order_relaxed);
                const Pos most = unit > 0 ? (maxLength_ / unit) * unit : maxLength_;
                if (now_ - t.start >= most)
                {
                    finishTrack (t);
                    state = State::Closing;
                }
            }

            if (state == State::Closing && now_ >= t.end)
                t.state.store (state = State::Playing);

            if (state == State::Stopping && now_ >= t.switchAt)
                t.state.store (state = State::Stopped);
            else if (state == State::Starting && now_ >= t.switchAt)
                t.state.store (state = State::Playing);

            capture (t);

            const int length = t.length.load (std::memory_order_relaxed);
            const bool playing = state == State::Playing || state == State::Stopping;
            t.gain = std::clamp (t.gain + (playing ? ramp : -ramp), 0.0f, 1.0f);

            if (length > 0 && (playing || t.gain > 0.0f))
            {
                Pos pos = (now_ - t.start) % length;
                if (pos < 0)
                    pos += length;
                mix += t.data[(size_t) pos] * t.gain;
            }
        }

        const float out = mix * loopLevel + metronome() + (monitor ? in : 0.0f);
        output[s] = std::clamp (out, -1.0f, 1.0f);
        ++now_;
    }

    for (auto& t : tracks_)
    {
        const auto state = t.state.load();
        const int length = t.length.load();

        if ((state == State::Playing || state == State::Stopping || state == State::Starting) && length > 0)
            t.progress.store ((float) (((now_ - t.start) % length + length) % length) / (float) length);
        else if (state == State::Recording || state == State::Closing)
            t.progress.store ((float) std::max<Pos> (0, now_ - t.start) / (float) (length > 0 ? length : maxLength_));
    }
}
