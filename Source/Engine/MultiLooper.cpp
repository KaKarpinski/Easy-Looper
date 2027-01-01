#include "MultiLooper.h"

#include <cmath>
#include <future>

void MultiLooper::prepare (double sampleRate, double maxSeconds)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxSeconds_ = maxSeconds;
    maxLength_ = (int) (sampleRate_ * maxSeconds);
    fade_ = (int) (sampleRate_ * 0.005);
    ring_.assign ((size_t) kRing, Frame());
    now_ = 0;

    for (auto& t : tracks_)
    {
        t.data.assign ((size_t) (maxLength_ + fade_), Frame());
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
    const Pos newUnit = std::max<Pos> (1, std::llround ((double) oldUnit * ratio));

    sampleRate_ = newRate;
    maxLength_ = (int) (newRate * maxSeconds_);
    fade_ = (int) (newRate * 0.005);
    std::fill (ring_.begin(), ring_.end(), Frame());
    lastBeat_ = -1000000;

    for (auto& t : tracks_)
    {
        const auto state = t.state.load();
        const bool finished = state == State::Playing || state == State::Stopping
                           || state == State::Starting || state == State::Stopped;

        if (! finished)
        {
            clearTrack (t);
            t.data.assign ((size_t) (maxLength_ + fade_), Frame());
            continue;
        }

        const int oldLength = t.length.load();

        if (t.written < oldLength)
            std::fill (t.data.begin() + t.written, t.data.begin() + oldLength, Frame());
        keepSource (t, oldRate);

        const int newLength = (int) (std::llround ((double) oldLength / (double) oldUnit) * newUnit);
        setData (t, renderLoop (t.source, t.sourceRate, newLength, newRate, settings.tape), newLength);
    }

    moveToUnit (newUnit);
    stopIfAllEmpty();
}

void MultiLooper::keepSource (Track& t, double rate)
{
    if (t.sourceRate > 0.0)
        return;

    t.source.assign (t.data.begin(), t.data.begin() + t.length.load());
    t.sourceRate = rate;
}

void MultiLooper::setData (Track& t, std::vector<Frame> data, int length)
{
    data.resize ((size_t) (std::max (maxLength_, length) + fade_));
    t.data = std::move (data);
    t.length.store (length);
    t.written = length;
    t.blended = true;
    t.ready.store (true);
}

// Zachowuje miejsce w takcie. Starty są wielokrotnościami jednostki, więc przeliczamy je w jednostkach:
// kanały zostają idealnie zsynchronizowane mimo zaokrągleń.
void MultiLooper::moveToUnit (Pos newUnit) noexcept
{
    const Pos oldUnit = unit_.load(), oldOrigin = origin_;
    if (oldUnit <= 0)
        return;

    const auto units = [&] (Pos position) { return std::llround ((double) (position - oldOrigin) / (double) oldUnit); };
    origin_ = now_ - std::llround ((double) (now_ - oldOrigin) * (double) newUnit / (double) oldUnit);
    for (auto& t : tracks_)
    {
        t.start = origin_ + units (t.start) * newUnit;
        t.switchAt = origin_ + units (t.switchAt) * newUnit;
    }
    unit_.store (newUnit);
}

bool MultiLooper::canChangeTempo() const noexcept
{
    return ! free_.load() && unit_.load() > 0 && hasFinishedLoop()
        && std::all_of (tracks_.begin(), tracks_.end(),
                        [] (const Track& t) { return t.ready.load() || t.state.load() == State::Empty; });
}

bool MultiLooper::isTempoChanged() const noexcept
{
    return std::any_of (tracks_.begin(), tracks_.end(), [this] (const Track& t)
    {
        return t.ready.load() && t.sourceRate > 0.0 && isStretched (t.source.size(), t.sourceRate, t.length.load(), sampleRate_);
    });
}

MultiLooper::TempoChange MultiLooper::renderTempo (double bpm, bool tape) const
{
    TempoChange change;
    change.bpm = std::clamp (bpm, 20.0, 500.0);
    change.tape = tape;
    change.sampleRate = sampleRate_;
    if (! canChangeTempo())
        return change;

    const Pos oldUnit = unit_.load();
    change.unit = std::max<Pos> (1, std::llround (sampleRate_ * 60.0 / change.bpm * beats_ * 4.0 / gridBeatUnit_));

    std::array<std::future<std::vector<Frame>>, kNumTracks> jobs;
    for (size_t i = 0; i < tracks_.size(); ++i)
    {
        const auto& t = tracks_[i];
        change.signature[i] = t.generation.load();
        if (! t.ready.load())
            continue;

        const int length = t.length.load();
        const bool useSource = t.sourceRate > 0.0;
        const double rate = useSource ? t.sourceRate : sampleRate_;
        auto source = useSource ? t.source : std::vector<Frame> (t.data.begin(), t.data.begin() + length);
        const int newLength = (int) (std::llround ((double) length / (double) oldUnit) * change.unit);

        if (newLength > 0 && ! source.empty())
            jobs[i] = std::async (std::launch::async, [source = std::move (source), rate, newLength, tape, target = sampleRate_]
            {
                return renderLoop (source, rate, newLength, target, tape);
            });
    }

    for (size_t i = 0; i < jobs.size(); ++i)
        if (jobs[i].valid())
            change.audio[i] = jobs[i].get();

    return change;
}

bool MultiLooper::applyTempo (TempoChange change)
{
    if (change.unit <= 0 || std::fabs (change.sampleRate - sampleRate_) > 0.5 || ! canChangeTempo())
        return false;

    // Kanał wyczyszczony w trakcie liczenia nie przeszkadza, ale nagrany od nowa już tak.
    for (size_t i = 0; i < tracks_.size(); ++i)
        if (tracks_[i].ready.load() && (change.audio[i].empty() || tracks_[i].generation.load() != change.signature[i]))
            return false;

    for (size_t i = 0; i < tracks_.size(); ++i)
    {
        auto& t = tracks_[i];
        if (! t.ready.load())
            continue;

        keepSource (t, sampleRate_);
        const int length = (int) change.audio[i].size();
        setData (t, std::move (change.audio[i]), length);
        t.generation.fetch_add (1);
    }

    moveToUnit (change.unit);
    gridBpm_.store (change.bpm);
    settings.bpm.store (change.bpm);
    settings.tape.store (change.tape);
    return true;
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
        const bool stretched = t.sourceRate > 0.0 && isStretched (t.source.size(), t.sourceRate, length, sampleRate_);
        const bool useSource = t.sourceRate > 0.0 && ! stretched;
        const auto& from = useSource ? t.source : t.data;
        e.sampleRate = useSource ? t.sourceRate : sampleRate_;
        e.units = (int) std::llround ((double) length / (double) unit);
        e.playing = state == State::Playing || state == State::Stopping || t.held.load();
        e.audio.assign (from.begin(), useSource ? from.end() : from.begin() + length);
        if (stretched)
        {
            e.original = t.source;
            e.originalRate = t.sourceRate;
        }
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
        for (auto* audio : { &e.audio, &e.original })
        {
            const auto samples = std::llround ((double) audio->size() * shift / e.units);
            std::rotate (audio->begin(), audio->begin() + samples, audio->end());
        }
    }

    return result;
}

void MultiLooper::importTracks (const std::array<ExportedTrack, kNumTracks>& imported, bool startNow)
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

    latchGrid();
    const double unit = (double) first->audio.size() / first->units * sampleRate_ / first->sampleRate;
    unit_.store (std::max<Pos> (1, std::llround (unit)));
    origin_ = now_;

    for (size_t i = 0; i < imported.size(); ++i)
    {
        const auto& e = imported[i];
        if (e.units <= 0 || e.audio.empty())
            continue;

        auto& t = tracks_[i];
        const int length = (int) (e.units * unit_.load());
        const bool exact = length == (int) e.audio.size() && std::fabs (e.sampleRate - sampleRate_) < 0.5;

        const bool hasOriginal = ! e.original.empty() && e.originalRate > 0.0;
        if (hasOriginal || ! exact)
        {
            t.source = hasOriginal ? e.original : e.audio;
            t.sourceRate = hasOriginal ? e.originalRate : e.sampleRate;
        }

        t.start = origin_;
        t.startUnits.store (0);
        setData (t, exact ? e.audio : renderLoop (t.source, t.sourceRate, length, sampleRate_, settings.tape), length);
        t.held.store (e.playing && ! startNow);
        t.state.store (e.playing && startNow ? State::Playing : State::Stopped);
    }

    paused_.store (! startNow);
    running_.store (true);
}

void MultiLooper::clearTrack (Track& t) noexcept
{
    t.state.store (State::Empty);
    t.held.store (false);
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
    paused_.store (false);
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

const MultiLooper::Track* MultiLooper::longestPlaying() const noexcept
{
    const Track* longest = nullptr;

    for (const auto& t : tracks_)
    {
        const auto s = t.state.load();
        if ((s == State::Playing || s == State::Stopping)
            && (longest == nullptr || t.length.load() > longest->length.load()))
            longest = &t;
    }

    return longest;
}

bool MultiLooper::isRecording() const noexcept
{
    return std::any_of (tracks_.begin(), tracks_.end(), [] (const Track& t)
    {
        const auto s = t.state.load();
        return s == State::Armed || s == State::Recording || s == State::Closing;
    });
}

double MultiLooper::barLength() const noexcept
{
    return sampleRate_ * 60.0 / std::clamp (settings.bpm.load(), 20.0, 500.0)
         * std::clamp (settings.beatsPerBar.load(), 1, 32) * 4.0 / std::clamp (settings.beatUnit.load(), 1, 32);
}

void MultiLooper::latchGrid() noexcept
{
    free_.store (settings.freeMode.load());
    beats_.store (std::clamp (settings.beatsPerBar.load(), 1, 32));
    gridBeatUnit_.store (std::clamp (settings.beatUnit.load(), 1, 32));
    gridBpm_.store (std::clamp (settings.bpm.load(), 20.0, 500.0));
    lastBeat_ = -1000000;
    hostErrorBlocks_ = 0;
}

void MultiLooper::shiftAll (Pos distance) noexcept
{
    origin_ += distance;
    for (auto& t : tracks_)
        t.start += distance;
    lastBeat_ = -1000000;
}

void MultiLooper::hostStopped() noexcept
{
    paused_.store (true);
    for (auto& t : tracks_)
    {
        const auto s = t.state.load();
        if (s == State::Playing || s == State::Starting)
        {
            t.held.store (true);
            t.state.store (State::Stopped);
        }
        else if (s == State::Stopping)
        {
            t.state.store (State::Stopped);
        }
    }
}

void MultiLooper::hostStarted() noexcept
{
    paused_.store (false);
    for (auto& t : tracks_)
        if (t.held.exchange (false))
        {
            t.gain = 0.0f;
            t.state.store (State::Playing);
        }

    const auto* longest = longestPlaying();
    if (longest == nullptr || isRecording()) // siatki trwającego nagrania nie wolno ruszyć
        return;

    const Pos length = longest->length.load();
    const Pos barStart = now_ - (free_ ? 0 : hostSinceBar_);
    shiftAll ((((barStart - longest->start) % length) + length) % length);

    const Pos lap = nextLap();
    for (auto& t : tracks_)
    {
        t.gain = 0.0f;
        t.switchAt = lap;
    }
}

// Skok w projekcie albo narastające zaokrąglenia: dosuwa siatkę do taktu DAW.
void MultiLooper::followHost() noexcept
{
    const Pos unit = unit_.load();

    if (! running_.load() || free_ || unit == 0 || isRecording() || std::fabs (barLength() - (double) unit) > 2.0)
    {
        hostErrorBlocks_ = 0;
        return;
    }

    Pos error = (((now_ - origin_ - hostSinceBar_) % unit) + unit) % unit;
    if (error > unit / 2)
        error -= unit;

    const Pos tolerance = (Pos) (0.01 * sampleRate_);
    const bool steady = hostErrorBlocks_ > 0 && std::abs (error - hostError_) <= tolerance / 2;
    hostError_ = error;
    hostErrorBlocks_ = std::abs (error) <= tolerance ? 0 : (steady ? hostErrorBlocks_ + 1 : 1);

    if (hostErrorBlocks_ < 4) // pojedynczy niedokładny odczyt pozycji to jeszcze nie skok
        return;

    hostErrorBlocks_ = 0;
    shiftAll (error);
    for (auto& t : tracks_)
    {
        t.gain = 0.0f;
        t.switchAt += error;
    }
}

void MultiLooper::setHost (bool playing, double samplesSinceBar) noexcept
{
    const bool was = hostPlaying_;
    hostPlaying_ = playing;
    hostSinceBar_ = std::max<Pos> (0, std::llround (samplesSinceBar));

    if (playing && ! was)
        hostStarted();
    else if (was && ! playing)
        hostStopped();
    else if (playing)
        followHost();
}

// Najbliższy początek okrążenia najdłuższego grającego loopa. Wspólny dla wszystkich kanałów,
// więc przygotowane zmiany wchodzą razem także przy loopach różnej długości.
MultiLooper::Pos MultiLooper::nextLap() const noexcept
{
    if (const auto* longest = longestPlaying())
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
                latchGrid();
                running_.store (true);

                if (free_)
                {
                    unit_.store (0);
                    origin_ = now_;
                    // Pedał przez BT dociera później niż dźwięk, więc bierzemy 20 ms wstecz.
                    startTrack (t, now_, -(Pos) (0.02 * sampleRate_));
                }
                else
                {
                    const Pos unit = std::max<Pos> (1, std::llround (barLength()));
                    unit_.store (unit);

                    if (hostPlaying_) // projekt już gra, więc odliczanie jest zbędne
                    {
                        origin_ = now_ - hostSinceBar_;
                        startTrack (t, quantise (now_, unit / beats_ / 2), latency);
                    }
                    else
                    {
                        origin_ = now_ + unit; // takt odliczania
                        startTrack (t, origin_, latency);
                    }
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
            t.held.store (false);
            if (! anyAudible() && hostPlaying_ && ! free_) // w DAW od początku loopa, ale równo z taktem projektu
            {
                const Pos bar = quantise (now_, 0);
                shiftAll (bar - t.start);
                t.switchAt = bar;
                t.state.store (State::Starting);
            }
            else if (! anyAudible()) // cisza: ruszamy od początku tego loopa, zachowując relacje kanałów
            {
                shiftAll (now_ - t.start);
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

void MultiLooper::handleToggleAll() noexcept
{
    if (! running_.load() || isRecording())
        return;

    if (anyAudible())
    {
        hostStopped();
        return;
    }

    if (std::none_of (tracks_.begin(), tracks_.end(), [] (const Track& t) { return t.held.load(); }))
        for (auto& t : tracks_)
            t.held.store (t.state.load() == State::Stopped);

    hostStarted();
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
        t.data[(size_t) t.written] = source >= 0 ? ring_[(size_t) (source & (kRing - 1))] : Frame();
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

void MultiLooper::process (const float* inL, const float* inR, float* outL, float* outR, int numSamples) noexcept
{
    if (ring_.empty())
    {
        std::fill_n (outL, numSamples, 0.0f);
        std::fill_n (outR, numSamples, 0.0f);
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

    for (int n = toggles_.exchange (0); n > 0; --n)
        handleToggleAll();

    if (paused_.load() && anyAudible()) // kanał ruszył z pedału
        paused_.store (false);

    std::array<float, kNumTracks> levels;
    for (size_t i = 0; i < levels.size(); ++i)
        levels[i] = std::clamp (settings.trackLevels[i].load(), 0.0f, kMaxTrackLevel);

    const float ramp = 1.0f / (float) std::max (1, fade_);
    const float loopLevel = settings.loopLevel.load();
    const bool monitor = settings.monitor.load();
    const bool ducked = duck_.load();
    const float ceiling = settings.limitOutput.load() ? 1.0f : 1.0e6f;

    for (int s = 0; s < numSamples; ++s)
    {
        const Frame in { inL[s], inR[s] };
        ring_[(size_t) (now_ & (kRing - 1))] = in;

        Frame mix;

        for (size_t i = 0; i < tracks_.size(); ++i)
        {
            auto& t = tracks_[i];
            auto state = t.state.load (std::memory_order_relaxed);
            t.level += std::clamp (levels[i] - t.level, -ramp, ramp); // przesuwanie suwaka bez trzasków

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
                mix = mix + t.data[(size_t) pos] * (t.gain * t.level);
            }
        }

        const float click = metronome();
        duckGain_ = std::clamp (duckGain_ + (ducked ? -ramp : ramp), 0.0f, 1.0f);
        const Frame out = (mix * loopLevel + Frame { click, click }) * duckGain_ + (monitor ? in : Frame());
        outL[s] = std::clamp (out.l, -ceiling, ceiling);
        outR[s] = std::clamp (out.r, -ceiling, ceiling);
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
