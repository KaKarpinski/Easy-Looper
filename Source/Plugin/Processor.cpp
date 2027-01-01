#include "Processor.h"

namespace
{
    constexpr int kStateMagic = 0x32504c45; // "ELP2"
    constexpr int kLevelsMagic = 0x4c564c45;  // "ELVL", dopisane na końcu; starsze projekty tego nie mają

    class Editor final : public juce::AudioProcessorEditor
    {
    public:
        explicit Editor (LooperProcessor& p)
            : AudioProcessorEditor (p), processor_ (p), panel_ (p.core, { true, [this] { return status(); }, {} })
        {
            addAndMakeVisible (panel_);
            setSize (panel_.getWidth(), panel_.getHeight());
        }

        ~Editor() override { processor_.saveHardware(); }

        void resized() override { panel_.setBounds (getLocalBounds()); }

    private:
        juce::String status()
        {
            panel_.inputPeak = juce::jmax (panel_.inputPeak.load(), processor_.inputPeak.exchange (0.0f));
            return processor_.status();
        }

        LooperProcessor& processor_;
        LooperPanel panel_;
    };

    // FLAC 24-bit po normalizacji; osobno zapisany mnożnik zachowuje głośność także powyżej 0 dB.
    juce::MemoryBlock encode (const MultiLooper::ExportedTrack& track)
    {
        const int length = (int) track.audio.size();
        float peak = 1.0e-6f;
        for (const auto& f : track.audio)
            peak = juce::jmax (peak, std::abs (f.l), std::abs (f.r));

        juce::AudioBuffer<float> buffer (2, length);
        const float gain = 0.999f / peak;
        for (int s = 0; s < length; ++s)
        {
            buffer.setSample (0, s, track.audio[(size_t) s].l * gain);
            buffer.setSample (1, s, track.audio[(size_t) s].r * gain);
        }

        juce::MemoryBlock audio;
        {
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (audio, false);
            const auto options = juce::AudioFormatWriterOptions()
                                     .withSampleRate (track.sampleRate).withNumChannels (2).withBitsPerSample (24);
            auto writer = juce::FlacAudioFormat().createWriterFor (stream, options);
            if (writer == nullptr) // nietypowa częstotliwość
                writer = juce::WavAudioFormat().createWriterFor (stream, options);
            if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (buffer, 0, length))
                return {};
        }

        juce::MemoryBlock result;
        juce::MemoryOutputStream out (result, false);
        out.writeFloat (1.0f / gain);
        out.writeInt ((int) audio.getSize());
        out.write (audio.getData(), audio.getSize());
        out.flush();
        return result;
    }

    bool decode (juce::InputStream& in, MultiLooper::ExportedTrack& track)
    {
        const float gain = in.readFloat();
        const int size = in.readInt();
        if (size <= 0 || size > in.getNumBytesRemaining() || ! std::isfinite (gain))
            return false;

        juce::MemoryBlock audio;
        if ((int) in.readIntoMemoryBlock (audio, size) != size)
            return false;

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (std::make_unique<juce::MemoryInputStream> (std::move (audio))));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0
            || (double) reader->lengthInSamples > MultiLooper::kMaxStretchedSeconds * reader->sampleRate)
            return false;

        juce::AudioBuffer<float> buffer (2, (int) reader->lengthInSamples);
        if (! reader->read (&buffer, 0, buffer.getNumSamples(), 0, true, true))
            return false;

        track.sampleRate = reader->sampleRate;
        track.audio.resize ((size_t) buffer.getNumSamples());
        for (int s = 0; s < buffer.getNumSamples(); ++s)
            track.audio[(size_t) s] = Frame { buffer.getSample (0, s), buffer.getSample (1, s) } * gain;
        return true;
    }
}

LooperProcessor::LooperProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    properties_.setStorageParameters (LooperCore::propertiesOptions ("Easy Looper Plugin"));
    core.loadHardware (*properties_.getUserSettings());

    auto& s = core.looper.settings;
    s.monitor = true;       // efekt na ścieżce musi przepuszczać dźwięk
    s.limitOutput = false;  // o poziomy dba mikser
    s.clickOn = false;      // DAW ma swój metronom
    core.withAudioStopped = [this] (const std::function<void()>& change)
    {
        const juce::ScopedLock lock (getCallbackLock());
        change();
    };
}

LooperProcessor::~LooperProcessor() { saveHardware(); }

void LooperProcessor::saveHardware()
{
    core.saveHardware (*properties_.getUserSettings());
    properties_.saveIfNeeded();
}

void LooperProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const juce::ScopedLock lock (getCallbackLock());
    core.looper.changeSampleRate (sampleRate);
    // DAW nie podaje pluginom latencji karty: zakładamy bufor wejścia i wyjścia, resztę koryguje suwak.
    core.reportedLatency = 2 * samplesPerBlock;
    core.updateLatency();
    core.enableMidi();
}

bool LooperProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == layouts.getMainInputChannelSet()
        && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void LooperProcessor::readTransport()
{
    auto& s = core.looper.settings;
    juce::Optional<juce::AudioPlayHead::PositionInfo> position;
    if (auto* playHead = getPlayHead())
        position = playHead->getPosition();

    if (! position.hasValue())
    {
        hostTempo_ = false;
        hostPlaying_ = false;
        core.looper.setHost (false, 0.0);
        return;
    }

    const auto bpm = position->getBpm();
    hostTempo_ = bpm.hasValue() && *bpm > 0.0;
    if (hostTempo_)
        s.bpm = *bpm;

    if (const auto signature = position->getTimeSignature(); signature.hasValue() && signature->numerator > 0 && signature->denominator > 0)
    {
        s.beatsPerBar = signature->numerator;
        s.beatUnit = signature->denominator;
    }

    double sinceBar = 0.0;
    if (const auto ppq = position->getPpqPosition(); ppq.hasValue())
    {
        const double barLength = s.beatsPerBar.load() * 4.0 / s.beatUnit.load();
        const auto bar = position->getPpqPositionOfLastBarStart();
        double quarters = bar.hasValue() ? *ppq - *bar : -1.0;
        if (quarters < 0.0 || quarters >= barLength + 0.001) // host nie podaje początku taktu
            quarters = *ppq - std::floor (*ppq / barLength) * barLength;
        sinceBar = quarters * 60.0 / juce::jmax (1.0, s.bpm.load()) * getSampleRate();
    }

    hostPlaying_ = position->getIsPlaying();
    core.looper.setHost (hostPlaying_, sinceBar);
}

void LooperProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    for (const auto metadata : midi)
        core.hostMidi (metadata.getMessage());
    midi.clear();

    const int channels = buffer.getNumChannels(), samples = buffer.getNumSamples();
    if (channels == 0 || samples == 0)
        return;

    readTransport();

    const float peak = buffer.getMagnitude (0, samples);
    if (peak > inputPeak.load())
        inputPeak = peak;

    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (channels > 1 ? 1 : 0);
    core.looper.process (left, right, left, right, samples);
}

juce::String LooperProcessor::status() const
{
    const auto latency = juce::String (core.reportedLatency.load() * 1000.0 / core.looper.getSampleRate(), 1);
    if (! hostTempo_)
        return juce::String::fromUTF8 ("DAW: brak informacji o tempie");

    const auto grid = core.looper.getGrid();
    const double bpm = core.looper.settings.bpm;
    if (core.looper.isRunning() && ! grid.free && std::abs (grid.bpm - bpm) > 0.01)
        return juce::String::fromUTF8 ("Uwaga: loopy nagrano w ") + juce::String (grid.bpm, 1) + " BPM, a projekt ma "
             + juce::String (bpm, 1);

    return "DAW: " + juce::String (hostPlaying_ ? "gra" : "stoi") + "   |   "
         + juce::String::fromUTF8 ("szacowana latencja ") + latency + " ms";
}

void LooperProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    const juce::ScopedLock lock (stateLock_);
    const auto signature = core.looper.contentSignature();
    const auto tracks = core.looper.exportTracks();
    const auto grid = core.looper.getGrid();
    const auto& s = core.looper.settings;

    juce::MemoryOutputStream out (destination, false);
    out.writeInt (kStateMagic);
    out.writeBool (s.freeMode);
    out.writeBool (s.clickOn);
    out.writeBool (s.monitor);
    out.writeFloat (s.clickLevel);
    out.writeFloat (s.loopLevel);
    out.writeDouble (grid.bpm);
    out.writeInt (grid.beats);
    out.writeInt (grid.beatUnit);

    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const auto& track = tracks[i];
        auto& cache = cachedAudio_[i];

        if (track.audio.empty())
            cache.reset();
        else if (cache.isEmpty() || signature[i] != cachedSignature_[i])
            cache = encode (track);

        out.writeInt (cache.isEmpty() ? 0 : track.units);
        out.writeBool (track.playing);
        out.write (cache.getData(), cache.getSize());
    }
    out.writeInt (kLevelsMagic);
    for (const auto& level : s.trackLevels)
        out.writeFloat (level);
    cachedSignature_ = signature;
}

void LooperProcessor::setStateInformation (const void* data, int size)
{
    juce::MemoryInputStream in (data, (size_t) juce::jmax (0, size), false);
    if (size < 40 || in.readInt() != kStateMagic)
        return;

    const bool freeMode = in.readBool(), click = in.readBool(), monitor = in.readBool();
    const float clickLevel = in.readFloat(), loopLevel = in.readFloat();
    const double bpm = in.readDouble();
    const int beats = in.readInt(), beatUnit = in.readInt();

    std::array<MultiLooper::ExportedTrack, MultiLooper::kNumTracks> tracks;
    for (auto& track : tracks)
    {
        const int units = in.readInt();
        track.playing = in.readBool();
        if (units <= 0)
            continue;
        if (! decode (in, track))
        {
            core.message = juce::String::fromUTF8 ("Nie udało się wczytać loopów z projektu.");
            return;
        }
        track.units = units;
    }

    std::array<float, MultiLooper::kNumTracks> levels;
    levels.fill (1.0f);
    if (in.getNumBytesRemaining() >= 20 && in.readInt() == kLevelsMagic)
        for (auto& level : levels)
            if (const float value = in.readFloat(); std::isfinite (value))
                level = juce::jlimit (0.0f, MultiLooper::kMaxTrackLevel, value);

    core.withAudioStopped ([&]
    {
        auto& s = core.looper.settings;
        s.freeMode = freeMode;
        s.clickOn = click;
        s.monitor = monitor;
        s.clickLevel = juce::jlimit (0.0f, 1.0f, clickLevel);
        s.loopLevel = juce::jlimit (0.0f, 1.0f, loopLevel);
        for (size_t i = 0; i < levels.size(); ++i)
            s.trackLevels[i] = levels[i];
        if (bpm > 0.0 && beats > 0 && beatUnit > 0)
        {
            s.bpm = bpm;
            s.beatsPerBar = beats;
            s.beatUnit = beatUnit;
        }
        core.looper.importTracks (tracks, false);
    });
}

juce::AudioProcessorEditor* LooperProcessor::createEditor() { return new Editor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LooperProcessor(); }
