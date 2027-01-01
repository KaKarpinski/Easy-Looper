#include "LooperCore.h"

namespace
{
    juce::String pl (const char* text) { return juce::String::fromUTF8 (text); }
}

LooperCore::LooperCore()
{
    looper.prepare (48000.0);
    startTimer (500);
}

LooperCore::~LooperCore()
{
    stopTimer();
    inputs_.clear();
}

void LooperCore::updateLatency()
{
    const int extra = juce::roundToInt (latencyMs.load() * 0.001 * looper.getSampleRate());
    looper.settings.latencySamples = juce::jmax (0, reportedLatency.load() + extra);
}

juce::StringArray LooperCore::midiNames() const
{
    juce::StringArray names;
    for (const auto& input : inputs_)
        names.add (input->getName());
    return names;
}

juce::String LooperCore::lastMidi() const
{
    const juce::ScopedLock lock (lock_);
    return lastMidi_;
}

PadMapper::Pad LooperCore::getPad (int index) const
{
    const juce::ScopedLock lock (lock_);
    return mapper_.pads[(size_t) index];
}

int LooperCore::learningPad() const
{
    const juce::ScopedLock lock (lock_);
    return mapper_.learning;
}

void LooperCore::toggleLearn (int index)
{
    const juce::ScopedLock lock (lock_);
    mapper_.learn (mapper_.learning == index ? -1 : index);
}

void LooperCore::setSendsRelease (int index, bool shouldSkip)
{
    const juce::ScopedLock lock (lock_);
    auto& pad = mapper_.pads[(size_t) index];
    pad.sendsRelease = shouldSkip;
    pad.down = false;
}

void LooperCore::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& midi)
{
    directMidi_ = true;
    handleMidi (midi);
}

void LooperCore::hostMidi (const juce::MidiMessage& midi)
{
    if (! directMidi_)
        handleMidi (midi);
}

void LooperCore::handleMidi (const juce::MidiMessage& midi)
{
    const int size = midi.getRawDataSize();
    if (size < 2 || size > 3)
        return;

    const auto* raw = midi.getRawData();
    const int value = size > 2 ? raw[2] : 0;

    // Liczy się chwila odebrania: znaczniki czasu z Chocolate po BT bywają stare o kilkanaście sekund.
    const juce::ScopedLock lock (lock_);
    if (const auto pad = mapper_.process (raw[0], raw[1], value, juce::Time::getMillisecondCounterHiRes()))
        looper.press (*pad);

    lastMidi_ = midi.getDescription();
}

void LooperCore::timerCallback()
{
    if (! midiEnabled_)
        return;

    const auto available = juce::MidiInput::getAvailableDevices();

    std::erase_if (inputs_, [&] (const auto& input) { return ! available.contains (input->getDeviceInfo()); });

    for (const auto& info : available)
    {
        const bool open = std::any_of (inputs_.begin(), inputs_.end(),
                                       [&] (const auto& existing) { return existing->getIdentifier() == info.identifier; });
        if (! open)
            if (auto input = juce::MidiInput::openDevice (info.identifier, this))
            {
                input->start();
                inputs_.push_back (std::move (input));
            }
    }
}

juce::PropertiesFile::Options LooperCore::propertiesOptions (const juce::String& name)
{
    juce::PropertiesFile::Options options;
    options.applicationName = name;
    options.filenameSuffix = "settings";
    options.osxLibrarySubFolder = "Application Support";
    return options;
}

void LooperCore::loadHardware (juce::PropertiesFile& p)
{
    latencyMs = p.getDoubleValue ("latencyMs", 0.0);
    stereoInput = p.getBoolValue ("stereoInput", false);

    const juce::ScopedLock lock (lock_);
    for (int i = 0; i < PadMapper::kNumPads; ++i)
    {
        const auto parts = juce::StringArray::fromTokens (p.getValue ("pad" + juce::String (i)), " ", {});
        if (parts.size() == 4)
        {
            auto& pad = mapper_.pads[(size_t) i];
            pad.binding = { parts[0].getIntValue(), parts[1].getIntValue(), parts[2].getIntValue() };
            pad.sendsRelease = parts[3].getIntValue() != 0;
        }
    }
}

void LooperCore::saveHardware (juce::PropertiesFile& p) const
{
    p.setValue ("latencyMs", latencyMs.load());
    p.setValue ("stereoInput", stereoInput.load());

    for (int i = 0; i < PadMapper::kNumPads; ++i)
    {
        const auto pad = getPad (i);
        p.setValue ("pad" + juce::String (i),
                    juce::String (pad.binding.status) + " " + juce::String (pad.binding.number) + " "
                        + juce::String (pad.binding.value) + " " + juce::String (pad.sendsRelease ? 1 : 0));
    }
}

LooperCore::Levels LooperCore::trackLevels() const
{
    Levels levels;
    for (size_t i = 0; i < levels.size(); ++i)
        levels[i] = looper.settings.trackLevels[i];
    return levels;
}

bool LooperCore::isSaved() const
{
    const auto signature = looper.contentSignature();
    const auto levels = trackLevels();
    for (size_t i = 0; i < levels.size(); ++i)
        if (signature[i] != 0 && std::abs (levels[i] - savedLevels_[i]) > 1.0e-6f) // głośność pustego kanału nie ma znaczenia
            return false;
    return signature == savedSignature_;
}

juce::File LooperCore::sessionsFolder()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Easy Looper");
}

bool LooperCore::changeTempo (double bpm, bool tape)
{
    auto change = looper.renderTempo (bpm, tape);

    looper.duck (true);
    juce::Thread::sleep (50); // kilka bloków audio, żeby loopy zdążyły płynnie ucichnąć
    bool ok = false;
    withAudioStopped ([&] { ok = looper.applyTempo (std::move (change)); });
    looper.duck (false);

    message = ok ? "Tempo: " + juce::String (juce::roundToInt (bpm * 10.0) / 10.0) + " BPM" + (looper.isTempoChanged() ? "" : " (oryginalne nagrania)")
                 : pl ("Tempo bez zmian: w tym czasie zmieniły się loopy. Spróbuj ponownie.");
    return ok;
}

namespace
{
    // 32-bit float: głośne nagrania nie są obcinane.
    bool writeWav (const juce::File& file, const std::vector<Frame>& audio, double sampleRate)
    {
        const int length = (int) audio.size();
        const bool stereo = std::any_of (audio.begin(), audio.end(), [] (const Frame& f) { return std::abs (f.l - f.r) > 0.0f; });
        juce::AudioBuffer<float> buffer (stereo ? 2 : 1, length);
        for (int s = 0; s < length; ++s)
        {
            buffer.setSample (0, s, audio[(size_t) s].l);
            if (stereo)
                buffer.setSample (1, s, audio[(size_t) s].r);
        }

        auto fileStream = std::make_unique<juce::FileOutputStream> (file);
        if (! fileStream->openedOk())
            return false;

        auto* raw = fileStream.get(); // własność przejmuje writer
        std::unique_ptr<juce::OutputStream> stream = std::move (fileStream);
        const auto options = juce::AudioFormatWriterOptions()
                                 .withSampleRate (sampleRate)
                                 .withNumChannels (buffer.getNumChannels())
                                 .withBitsPerSample (32)
                                 .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        const auto writer = juce::WavAudioFormat().createWriterFor (stream, options);
        return writer != nullptr && writer->writeFromAudioSampleBuffer (buffer, 0, length)
            && writer->flush() && raw->getStatus().wasOk();
    }

    bool readWav (const juce::File& file, std::vector<Frame>& audio, double& sampleRate)
    {
        auto stream = file.createInputStream();
        std::unique_ptr<juce::AudioFormatReader> reader (stream != nullptr ? juce::WavAudioFormat().createReaderFor (stream.release(), true) : nullptr);
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0
            || (double) reader->lengthInSamples > MultiLooper::kMaxStretchedSeconds * reader->sampleRate)
            return false;

        juce::AudioBuffer<float> buffer (2, (int) reader->lengthInSamples);
        if (! reader->read (&buffer, 0, buffer.getNumSamples(), 0, true, true)) // mono trafia do obu kanałów
            return false;

        audio.resize ((size_t) buffer.getNumSamples());
        for (int s = 0; s < buffer.getNumSamples(); ++s)
            audio[(size_t) s] = { buffer.getSample (0, s), buffer.getSample (1, s) };
        sampleRate = reader->sampleRate;
        return true;
    }
}

bool LooperCore::saveLoops (const juce::File& parent)
{
    const auto signature = looper.contentSignature();
    const auto levels = trackLevels();
    const auto tracks = looper.exportTracks();
    const auto grid = looper.getGrid();

    auto name = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S");
    if (! grid.free)
        name << " " << juce::String (juce::roundToInt (grid.bpm * 10.0) / 10.0) << " BPM";
    const auto folder = parent.getNonexistentChildFile (name, "", true);

    juce::StringArray saved;
    juce::Array<juce::var> list;
    bool ok = true;

    for (int i = 0; i < MultiLooper::kNumTracks && ok; ++i)
    {
        const auto& track = tracks[(size_t) i];
        if (track.audio.empty())
            continue;

        ok = folder.createDirectory().wasOk();
        const auto letter = juce::String::charToString ((juce::juce_wchar) ('A' + i));
        const auto file = folder.getChildFile (letter + ".wav");
        ok = ok && writeWav (file, track.audio, track.sampleRate);

        auto* info = new juce::DynamicObject;
        info->setProperty ("track", letter);
        info->setProperty ("file", file.getFileName());
        info->setProperty ("units", track.units);
        info->setProperty ("playing", track.playing);
        info->setProperty ("level", levels[(size_t) i]); // WAV zostaje w oryginalnej głośności
        if (! track.original.empty()) // pozwala po otwarciu wrócić do pierwotnego tempa bez strat
        {
            const auto original = folder.getChildFile (letter + "-original.wav");
            ok = ok && writeWav (original, track.original, track.originalRate);
            info->setProperty ("original", original.getFileName());
        }
        list.add (info);
        saved.add (letter);
    }

    if (saved.isEmpty())
    {
        message = pl ("Nie ma jeszcze gotowych loopów.");
        return false;
    }

    auto* session = new juce::DynamicObject;
    const juce::var root (session);
    session->setProperty ("version", 1);
    session->setProperty ("mode", grid.free ? "free" : "metronome");
    session->setProperty ("bpm", grid.bpm);
    session->setProperty ("beatsPerBar", grid.beats);
    session->setProperty ("beatUnit", grid.beatUnit);
    session->setProperty ("tape", looper.settings.tape.load());
    session->setProperty ("tracks", list);
    ok = ok && folder.getChildFile ("session.json").replaceWithText (juce::JSON::toString (root));

    message = ok ? "Zapisano " + saved.joinIntoString (", ") + ":\n" + folder.getFileName()
                 : pl ("Nie udało się zapisać. Sprawdź miejsce na dysku i folder Muzyka.");
    if (ok)
    {
        savedSignature_ = signature;
        savedLevels_ = levels;
    }
    return ok;
}

// Najpierw sprawdzamy całą sesję, a dopiero potem ruszamy obecne loopy.
bool LooperCore::openLoops (const juce::File& folder)
{
    const auto fail = [this] (const juce::String& reason) { message = reason; return false; };

    const auto root = juce::JSON::parse (folder.getChildFile ("session.json"));
    const auto* list = root["tracks"].getArray();
    if (list == nullptr || list->isEmpty())
        return fail (pl ("W tym folderze nie ma zapisanej sesji."));
    if ((int) root["version"] != 1)
        return fail (pl ("Ta sesja pochodzi z nowszej wersji aplikacji."));

    const bool freeMode = root["mode"].toString() == "free";
    const double bpm = root["bpm"];
    const int beats = root["beatsPerBar"];
    const int beatUnit = root.hasProperty ("beatUnit") ? (int) root["beatUnit"] : 4;
    if (! freeMode && (bpm < 20.0 || bpm > 500.0 || beats < 1 || beats > 32 || beatUnit < 1 || beatUnit > 32))
        return fail (pl ("Plik session.json jest uszkodzony."));

    std::array<MultiLooper::ExportedTrack, MultiLooper::kNumTracks> tracks;
    Levels levels;
    levels.fill (1.0f);
    double unitSeconds = freeMode ? 0.0 : 60.0 / bpm * beats * 4.0 / beatUnit;

    for (const auto& info : *list)
    {
        const auto letter = info["track"].toString();
        const int index = letter.length() == 1 ? (int) letter[0] - 'A' : -1;
        const int units = info["units"];
        const auto name = info["file"].toString();
        if (index < 0 || index >= MultiLooper::kNumTracks || units < 1 || name != juce::File::createLegalFileName (name))
            return fail (pl ("Plik session.json jest uszkodzony."));

        auto& track = tracks[(size_t) index];
        if (! readWav (folder.getChildFile (name), track.audio, track.sampleRate))
            return fail (pl ("Brakuje pliku lub nie da się go odczytać: ") + name);

        const double seconds = (double) track.audio.size() / track.sampleRate;
        if (unitSeconds <= 0.0)
            unitSeconds = seconds / units;
        if (std::abs (seconds - units * unitSeconds) > 0.01)
            return fail (pl ("Długość pliku nie zgadza się z sesją: ") + name);

        // Bez oryginału loop i tak zagra, tylko dalsze zmiany tempa będą liczone z tej wersji.
        const auto original = info["original"].toString();
        if (original.isNotEmpty() && original == juce::File::createLegalFileName (original)
            && ! readWav (folder.getChildFile (original), track.original, track.originalRate))
            track.original.clear();

        track.units = units;
        track.playing = info["playing"];
        if (info.hasProperty ("level"))
            levels[(size_t) index] = juce::jlimit (0.0f, MultiLooper::kMaxTrackLevel, (float) info["level"]);
    }

    withAudioStopped ([&]
    {
        // Razem z importem: w pluginie process() nadpisuje tempo wartością z DAW.
        auto& settings = looper.settings;
        settings.freeMode = freeMode;
        settings.tape = (bool) root["tape"];
        for (size_t i = 0; i < levels.size(); ++i)
            settings.trackLevels[i] = levels[i];
        if (! freeMode)
        {
            settings.bpm = bpm;
            settings.beatsPerBar = beats;
            settings.beatUnit = beatUnit;
        }
        looper.importTracks (tracks);
    });
    savedSignature_ = looper.contentSignature();
    savedLevels_ = levels;
    message = "Otwarto:\n" + folder.getFileName();
    return true;
}
