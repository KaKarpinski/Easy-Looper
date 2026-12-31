#include "MainComponent.h"

namespace
{
    using State = MultiLooper::State;

    juce::String pl (const char* text) { return juce::String::fromUTF8 (text); }

    juce::Colour colourFor (State state)
    {
        switch (state)
        {
            case State::Empty:     return juce::Colour (0xff1d2939);
            case State::Armed:     return juce::Colour (0xffb54708);
            case State::Recording: return juce::Colour (0xffb42318);
            case State::Closing:   return juce::Colour (0xffb42318);
            case State::Playing:   return juce::Colour (0xff067647);
            case State::Stopping:  return juce::Colour (0xff4d6b2f);
            case State::Starting:  return juce::Colour (0xff175cd3);
            case State::Stopped:   return juce::Colour (0xff475467);
        }
        return {};
    }

    juce::String nameFor (State state)
    {
        switch (state)
        {
            case State::Empty:     return "PUSTY";
            case State::Armed:     return "CZEKA NA TAKT";
            case State::Recording: return "NAGRYWA";
            case State::Closing:   return pl ("KOŃCZY TAKT");
            case State::Playing:   return "GRA";
            case State::Stopping:  return pl ("ZARAZ STOP");
            case State::Starting:  return pl ("ZARAZ START");
            case State::Stopped:   return "STOP";
        }
        return {};
    }
}

void PadComponent::paint (juce::Graphics& g)
{
    const auto state = looper_.getState (index_);
    auto area = getLocalBounds().toFloat();

    g.setColour (colourFor (state));
    g.fillRoundedRectangle (area, 10.0f);

    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (56.0f, juce::Font::bold));
    g.drawText (juce::String::charToString ((juce::juce_wchar) ('A' + index_)), getLocalBounds().withTrimmedBottom (70), juce::Justification::centred);
    g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    g.drawText (nameFor (state), getLocalBounds().removeFromBottom (78).removeFromTop (22), juce::Justification::centred);

    if (const int length = looper_.getLength (index_); length > 0)
    {
        auto text = juce::String (length / looper_.getSampleRate(), 1) + " s";
        if (const double units = looper_.getUnits (index_); units > 0.0)
            text << pl ("  ·  ×") << juce::roundToInt (units);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (text, getLocalBounds().removeFromBottom (54).removeFromTop (20), juce::Justification::centred);
    }

    auto bar = area.reduced (14.0f).removeFromBottom (8.0f);
    g.setColour (juce::Colours::black.withAlpha (0.3f));
    g.fillRoundedRectangle (bar, 4.0f);
    g.setColour (juce::Colours::white);
    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, looper_.getProgress (index_))), 4.0f);
}

MainComponent::MainComponent (bool openDevices)
{
    juce::PropertiesFile::Options options;
    options.applicationName = "Easy Looper";
    options.filenameSuffix = "settings";
    options.osxLibrarySubFolder = "Application Support";
    properties_.setStorageParameters (options);

    looper_.prepare (48000.0);

    for (int i = 0; i < MultiLooper::kNumTracks; ++i)
    {
        addAndMakeVisible (pads_.add (new PadComponent (looper_, i)));

        auto* learn = learnButtons_.add (new juce::TextButton);
        learn->onClick = [this, i]
        {
            const juce::ScopedLock lock (mapperLock_);
            mapper_.learn (mapper_.learning == i ? -1 : i);
        };
        addAndMakeVisible (learn);

        auto* release = releaseToggles_.add (new juce::ToggleButton (pl ("Pomiń puszczenie")));
        release->setTooltip (pl ("Włącz, jeśli pedał wysyła ten sam komunikat przy naciśnięciu i puszczeniu"));
        release->onClick = [this, i, release]
        {
            const juce::ScopedLock lock (mapperLock_);
            auto& pad = mapper_.pads[(size_t) i];
            pad.sendsRelease = release->getToggleState();
            pad.down = false;
        };
        addAndMakeVisible (release);
    }

    mode_.addItem ("Do metronomu", 1);
    mode_.addItem (pl ("Free (A wyznacza długość)"), 2);
    mode_.onChange = [this] { looper_.settings.freeMode = mode_.getSelectedId() == 2; };
    for (int b : { 2, 3, 4, 5, 6, 7 })
        beats_.addItem (juce::String (b) + "/4", b);
    beats_.onChange = [this] { looper_.settings.beatsPerBar = beats_.getSelectedId(); };
    addAndMakeVisible (mode_);
    addAndMakeVisible (beats_);

    const auto slider = [this] (juce::Slider& s, juce::Label& label, const juce::String& text,
                                double min, double max, double step, const juce::String& suffix)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 24);
        s.setRange (min, max, step);
        s.setTextValueSuffix (suffix);
        label.setText (text, juce::dontSendNotification);
        addAndMakeVisible (s);
        addAndMakeVisible (label);
    };
    slider (bpm_, bpmLabel_, "Tempo", 40, 240, 1, " BPM");
    slider (clickLevel_, clickLabel_, pl ("Głośność metronomu"), 0, 100, 1, " %");
    slider (loopLevel_, loopLabel_, pl ("Głośność loopów"), 0, 100, 1, " %");
    slider (latency_, latencyLabel_, "Korekta latencji", -100, 200, 1, " ms");
    bpm_.onValueChange = [this] { looper_.settings.bpm = bpm_.getValue(); };
    clickLevel_.onValueChange = [this] { looper_.settings.clickLevel = (float) clickLevel_.getValue() / 100.0f; };
    loopLevel_.onValueChange = [this] { looper_.settings.loopLevel = (float) loopLevel_.getValue() / 100.0f; };
    latency_.onValueChange = [this] { updateLatency(); };

    click_.onClick = [this] { looper_.settings.clickOn = click_.getToggleState(); };
    monitor_.onClick = [this] { looper_.settings.monitor = monitor_.getToggleState(); };
    clearAll_.onClick = [this] { looper_.clearAll(); };
    audio_.onClick = [this] { showAudioSettings(); };
    save_.onClick = [this] { saveAndReport(); };
    open_.onClick = [this] { chooseSession(); };
    showSaved_.onClick = []
    {
        sessionsFolder().createDirectory();
        sessionsFolder().startAsProcess();
    };
    for (auto* c : std::initializer_list<juce::Component*> { &click_, &monitor_, &clearAll_, &audio_, &audioLabel_, &midiLabel_,
                                                                  &save_, &open_, &showSaved_, &saveLabel_ })
        addAndMakeVisible (c);

    loadSettings();
    setSize (820, 600);
    setWantsKeyboardFocus (true);
    startTimerHz (30);

    if (! openDevices)
        return;

    refreshMidiInputs();

    juce::Component::SafePointer<MainComponent> safe (this);
    juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [safe] (bool granted)
    {
        if (safe == nullptr)
            return;
        // Pierwsze otwarcie audio potrafi trwać kilka sekund, więc najpierw pokazujemy okno.
        juce::Timer::callAfterDelay (200, [safe, granted]
        {
            if (safe == nullptr)
                return;
            safe->grabKeyboardFocus();
            const auto saved = safe->properties_.getUserSettings()->getXmlValue ("audio");
            safe->devices_.initialise (granted ? 2 : 0, 2, saved.get(), true);
            safe->devices_.addAudioCallback (safe.getComponent());
        });
    });
}

MainComponent::~MainComponent()
{
    stopTimer();
    midiInputs_.clear();
    devices_.removeAudioCallback (this);
    saveSettings();
}

void MainComponent::loadSettings()
{
    auto* p = properties_.getUserSettings();
    const auto notify = juce::sendNotificationSync;

    mode_.setSelectedId (p->getIntValue ("mode", 1), notify);
    beats_.setSelectedId (p->getIntValue ("beats", 4), notify);
    bpm_.setValue (p->getDoubleValue ("bpm", 100.0), notify);
    clickLevel_.setValue (p->getDoubleValue ("clickLevel", 40.0), notify);
    loopLevel_.setValue (p->getDoubleValue ("loopLevel", 100.0), notify);
    latency_.setValue (p->getDoubleValue ("latencyMs", 0.0), notify);
    click_.setToggleState (p->getBoolValue ("click", true), juce::dontSendNotification);
    looper_.settings.clickOn = click_.getToggleState();
    // Odsłuch celowo zawsze startuje wyłączony: mikrofon + głośniki = sprzężenie.

    for (int i = 0; i < PadMapper::kNumPads; ++i)
    {
        auto& pad = mapper_.pads[(size_t) i];
        const auto key = "pad" + juce::String (i);
        const auto parts = juce::StringArray::fromTokens (p->getValue (key), " ", {});
        if (parts.size() == 4)
        {
            pad.binding = { parts[0].getIntValue(), parts[1].getIntValue(), parts[2].getIntValue() };
            pad.sendsRelease = parts[3].getIntValue() != 0;
        }
        releaseToggles_[i]->setToggleState (pad.sendsRelease, juce::dontSendNotification);
    }
}

void MainComponent::saveSettings()
{
    auto* p = properties_.getUserSettings();
    p->setValue ("mode", mode_.getSelectedId());
    p->setValue ("beats", beats_.getSelectedId());
    p->setValue ("bpm", bpm_.getValue());
    p->setValue ("clickLevel", clickLevel_.getValue());
    p->setValue ("loopLevel", loopLevel_.getValue());
    p->setValue ("latencyMs", latency_.getValue());
    p->setValue ("click", click_.getToggleState());

    if (const auto state = devices_.createStateXml())
        p->setValue ("audio", state.get());

    for (int i = 0; i < PadMapper::kNumPads; ++i)
    {
        const auto& pad = mapper_.pads[(size_t) i];
        p->setValue ("pad" + juce::String (i),
                     juce::String (pad.binding.status) + " " + juce::String (pad.binding.number) + " "
                         + juce::String (pad.binding.value) + " " + juce::String (pad.sendsRelease ? 1 : 0));
    }
    properties_.saveIfNeeded();
}

void MainComponent::updateLatency()
{
    const int extra = juce::roundToInt (latency_.getValue() * 0.001 * looper_.getSampleRate());
    looper_.settings.latencySamples = juce::jmax (0, reportedLatency_.load() + extra);
}

void MainComponent::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    // Przełączenie np. ze słuchawek na głośniki nie może skasować loopów.
    looper_.changeSampleRate (device->getCurrentSampleRate());
    mono_.setSize (1, juce::jmax (8192, device->getCurrentBufferSizeSamples()));
    reportedLatency_ = device->getInputLatencyInSamples() + device->getOutputLatencyInSamples();
}

void MainComponent::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                                      int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;

    for (int offset = 0; offset < numSamples;)
    {
        const int n = juce::jmin (numSamples - offset, mono_.getNumSamples());
        auto* mono = mono_.getWritePointer (0);
        juce::FloatVectorOperations::clear (mono, n);

        for (int c = 0; c < numIn; ++c)
            if (in[c] != nullptr)
                juce::FloatVectorOperations::add (mono, in[c] + offset, n);

        const float peak = mono_.getMagnitude (0, 0, n);
        if (peak > inputPeak_.load())
            inputPeak_ = peak;

        looper_.process (mono, mono, n);

        for (int c = 0; c < numOut; ++c)
            if (out[c] != nullptr)
                juce::FloatVectorOperations::copy (out[c] + offset, mono, n);

        offset += n;
    }
}

void MainComponent::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message)
{
    const int size = message.getRawDataSize();
    if (size < 2 || size > 3)
        return;

    const auto* raw = message.getRawData();
    const int value = size > 2 ? raw[2] : 0;

    // Liczy się chwila odebrania: znaczniki czasu z Chocolate po BT bywają stare o kilkanaście sekund.
    const juce::ScopedLock lock (mapperLock_);
    if (const auto pad = mapper_.process (raw[0], raw[1], value, juce::Time::getMillisecondCounterHiRes()))
        looper_.press (*pad);

    lastMidi_ = message.getDescription();
}

void MainComponent::refreshMidiInputs()
{
    const auto available = juce::MidiInput::getAvailableDevices();

    std::erase_if (midiInputs_, [&] (const auto& input)
    {
        return ! available.contains (input->getDeviceInfo());
    });

    for (const auto& info : available)
    {
        const bool open = std::any_of (midiInputs_.begin(), midiInputs_.end(),
                                       [&] (const auto& input) { return input->getIdentifier() == info.identifier; });
        if (! open)
            if (auto input = juce::MidiInput::openDevice (info.identifier, this))
            {
                input->start();
                midiInputs_.push_back (std::move (input));
            }
    }
}

void MainComponent::timerCallback()
{
    if (++ticks_ % 30 == 0 && devices_.getCurrentAudioDevice() != nullptr)
        refreshMidiInputs();

    updateLatency();

    const bool running = looper_.isRunning();
    const bool freeMode = mode_.getSelectedId() == 2;
    mode_.setEnabled (! running);
    beats_.setEnabled (! running && ! freeMode);
    bpm_.setEnabled (! running && ! freeMode);
    updateSaveButton();

    juce::String midi;
    {
        const juce::ScopedLock lock (mapperLock_);
        midi = lastMidi_;

        for (int i = 0; i < PadMapper::kNumPads; ++i)
        {
            const auto& b = mapper_.pads[(size_t) i].binding;
            const int kind = b.status & 0xF0;
            const auto text = kind == 0xB0 ? "CC " + juce::String (b.number) + " = " + juce::String (b.value)
                            : kind == 0x90 ? "Nuta " + juce::String (b.number)
                            : kind == 0xC0 ? "PC " + juce::String (b.number)
                                           : juce::String ("brak");
            learnButtons_[i]->setButtonText (mapper_.learning == i ? pl ("Naciśnij pedał…") : "MIDI: " + text);
        }
    }

    juce::StringArray names;
    for (const auto& input : midiInputs_)
        names.add (input->getName());
    midiLabel_.setText ("MIDI: " + (names.isEmpty() ? pl ("brak urządzeń") : names.joinIntoString (", "))
                            + "   |   ostatni komunikat: " + midi, juce::dontSendNotification);

    if (auto* device = devices_.getCurrentAudioDevice())
        audioLabel_.setText ("Audio: " + device->getName() + "   |   "
                                 + juce::String (reportedLatency_.load() * 1000.0 / looper_.getSampleRate(), 1) + " ms latencji",
                             juce::dontSendNotification);
    else
        audioLabel_.setText (pl ("Audio: brak urządzenia"), juce::dontSendNotification);

    meter_ = juce::jmax (inputPeak_.exchange (0.0f), meter_ * 0.85f);
    for (auto* pad : pads_)
        pad->repaint();
    repaint (beatArea_);
    repaint (meterArea_);
}

juce::File MainComponent::sessionsFolder()
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Easy Looper");
}

void MainComponent::updateSaveButton()
{
    const bool any = looper_.hasFinishedLoop();
    const bool saved = any && looper_.contentSignature() == savedSignature_;
    save_.setEnabled (any && ! saved);
    save_.setButtonText (saved ? pl ("Zapisano ✓") : "Zapisz loopy");
}

void MainComponent::saveAndReport()
{
    const bool ok = saveLoops (sessionsFolder());
    updateSaveButton();

    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon)
                                      .withTitle (ok ? pl ("Loopy zapisane") : pl ("Nie zapisano loopów"))
                                      .withMessage (saveLabel_.getText())
                                      .withButton ("OK")
                                      .withAssociatedComponent (this),
                                  nullptr);
}

bool MainComponent::saveLoops (const juce::File& parent)
{
    const auto signature = looper_.contentSignature();
    const auto tracks = looper_.exportTracks();
    const bool freeMode = mode_.getSelectedId() == 2; // zablokowane, dopóki istnieją loopy

    auto name = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S");
    if (! freeMode)
        name << " " << juce::roundToInt (bpm_.getValue()) << " BPM";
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
        auto fileStream = std::make_unique<juce::FileOutputStream> (file);

        if (ok && (ok = fileStream->openedOk()))
        {
            // 32-bit float: głośne nagrania nie są obcinane.
            auto* raw = fileStream.get(); // własność przejmuje writer
            std::unique_ptr<juce::OutputStream> stream = std::move (fileStream);
            const auto options = juce::AudioFormatWriterOptions()
                                     .withSampleRate (track.sampleRate)
                                     .withNumChannels (1)
                                     .withBitsPerSample (32)
                                     .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
            const auto writer = juce::WavAudioFormat().createWriterFor (stream, options);
            if ((ok = writer != nullptr))
            {
                const float* channels[] { track.audio.data() };
                ok = writer->writeFromFloatArrays (channels, 1, (int) track.audio.size()) && writer->flush()
                  && raw->getStatus().wasOk();
            }
        }

        auto* info = new juce::DynamicObject;
        info->setProperty ("track", letter);
        info->setProperty ("file", file.getFileName());
        info->setProperty ("units", track.units);
        info->setProperty ("playing", track.playing);
        list.add (info);
        saved.add (letter);
    }

    if (saved.isEmpty())
    {
        saveLabel_.setText (pl ("Nie ma jeszcze gotowych loopów."), juce::dontSendNotification);
        return false;
    }

    auto* session = new juce::DynamicObject;
    const juce::var root (session);
    session->setProperty ("version", 1);
    session->setProperty ("mode", freeMode ? "free" : "metronome");
    session->setProperty ("bpm", bpm_.getValue());
    session->setProperty ("beatsPerBar", beats_.getSelectedId());
    session->setProperty ("tracks", list);
    ok = ok && folder.getChildFile ("session.json").replaceWithText (juce::JSON::toString (root));

    saveLabel_.setText (ok ? "Zapisano " + saved.joinIntoString (", ") + ":\n" + folder.getFileName()
                           : pl ("Nie udało się zapisać. Sprawdź miejsce na dysku i folder Muzyka."),
                        juce::dontSendNotification);
    if (ok)
        savedSignature_ = signature;
    return ok;
}

void MainComponent::chooseSession()
{
    sessionsFolder().createDirectory();
    chooser_ = std::make_unique<juce::FileChooser> (pl ("Wybierz folder z zapisanymi loopami"), sessionsFolder(), "*.json");

    using Flags = juce::FileBrowserComponent;
    chooser_->launchAsync (Flags::openMode | Flags::canSelectFiles | Flags::canSelectDirectories, [this] (const juce::FileChooser& chooser)
    {
        const auto chosen = chooser.getResult();
        if (chosen == juce::File())
            return;

        const auto folder = chosen.isDirectory() ? chosen : chosen.getParentDirectory();
        juce::Component::SafePointer<MainComponent> safe (this);
        const auto open = [safe, folder]
        {
            if (safe == nullptr)
                return;
            const auto error = safe->openLoops (folder);
            safe->saveLabel_.setText (error.isEmpty() ? "Otwarto:\n" + folder.getFileName() : error, juce::dontSendNotification);
        };

        if (! looper_.isRunning())
            return open();

        juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                          .withIconType (juce::MessageBoxIconType::WarningIcon)
                                          .withTitle (pl ("Zastąpić obecne loopy?"))
                                          .withMessage (pl ("Niezapisane kanały znikną."))
                                          .withButton (pl ("Zastąp"))
                                          .withButton ("Anuluj")
                                          .withAssociatedComponent (this),
                                      [open] (int button) { if (button == 1) open(); });
    });
}

// Najpierw sprawdzamy całą sesję, a dopiero potem ruszamy obecne loopy.
juce::String MainComponent::openLoops (const juce::File& folder)
{
    const auto root = juce::JSON::parse (folder.getChildFile ("session.json"));
    const auto* list = root["tracks"].getArray();
    if (list == nullptr || list->isEmpty())
        return pl ("W tym folderze nie ma zapisanej sesji.");
    if ((int) root["version"] != 1)
        return pl ("Ta sesja pochodzi z nowszej wersji aplikacji.");

    const bool freeMode = root["mode"].toString() == "free";
    const double bpm = root["bpm"];
    const int beats = root["beatsPerBar"];
    if (! freeMode && (bpm < 40.0 || bpm > 240.0 || beats < 2 || beats > 7))
        return pl ("Plik session.json jest uszkodzony.");

    std::array<MultiLooper::ExportedTrack, MultiLooper::kNumTracks> tracks;
    double unitSeconds = freeMode ? 0.0 : 60.0 / bpm * beats;
    juce::WavAudioFormat wav;

    for (const auto& info : *list)
    {
        const auto letter = info["track"].toString();
        const int index = letter.length() == 1 ? (int) letter[0] - 'A' : -1;
        const int units = info["units"];
        const auto name = info["file"].toString();
        if (index < 0 || index >= MultiLooper::kNumTracks || units < 1 || name != juce::File::createLegalFileName (name))
            return pl ("Plik session.json jest uszkodzony.");

        auto stream = folder.getChildFile (name).createInputStream();
        std::unique_ptr<juce::AudioFormatReader> reader (stream != nullptr ? wav.createReaderFor (stream.release(), true) : nullptr);
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
            return pl ("Brakuje pliku lub nie da się go odczytać: ") + name;

        const double seconds = (double) reader->lengthInSamples / reader->sampleRate;
        if (unitSeconds <= 0.0)
            unitSeconds = seconds / units;
        if (seconds > 61.0 || std::abs (seconds - units * unitSeconds) > 0.01)
            return pl ("Długość pliku nie zgadza się z sesją: ") + name;

        juce::AudioBuffer<float> buffer (1, (int) reader->lengthInSamples);
        if (! reader->read (&buffer, 0, buffer.getNumSamples(), 0, true, false))
            return pl ("Nie da się odczytać pliku: ") + name;

        auto& track = tracks[(size_t) index];
        track.audio.assign (buffer.getReadPointer (0), buffer.getReadPointer (0) + buffer.getNumSamples());
        track.sampleRate = reader->sampleRate;
        track.units = units;
        track.playing = info["playing"];
    }

    mode_.setSelectedId (freeMode ? 2 : 1, juce::sendNotificationSync);
    if (! freeMode)
    {
        beats_.setSelectedId (beats, juce::sendNotificationSync);
        bpm_.setValue (bpm, juce::sendNotificationSync);
    }

    const bool wasOpen = devices_.getCurrentAudioDevice() != nullptr;
    devices_.removeAudioCallback (this);
    looper_.importTracks (tracks);
    savedSignature_ = looper_.contentSignature();
    if (wasOpen)
        devices_.addAudioCallback (this);

    return {};
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    const auto modifiers = key.getModifiers();
    if (modifiers.isCommandDown() || modifiers.isCtrlDown() || modifiers.isAltDown()
        || juce::CharacterFunctions::toLowerCase (key.getTextCharacter()) != 'm')
        return false;

    click_.setToggleState (! click_.getToggleState(), juce::sendNotificationSync);
    looper_.settings.clickOn = click_.getToggleState();
    return true;
}

void MainComponent::showAudioSettings()
{
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (devices_, 0, 2, 0, 2, false, false, false, false);
    selector->setSize (520, 420);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (selector.release());
    options.dialogTitle = "Ustawienia audio";
    options.dialogBackgroundColour = juce::Colour (0xff1d2939);
    options.componentToCentreAround = this;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff101828));

    const int count = juce::jmax (1, beats_.getSelectedId());
    const int beat = looper_.getBeat();
    auto area = beatArea_.toFloat();
    const float width = area.getWidth() / (float) count;
    for (int i = 0; i < count; ++i)
    {
        g.setColour (i + 1 == beat ? (i == 0 ? juce::Colour (0xfff79009) : juce::Colours::white) : juce::Colour (0xff344054));
        g.fillRoundedRectangle (area.removeFromLeft (width).reduced (3.0f, 0.0f), 4.0f);
    }

    g.setColour (juce::Colour (0xff344054));
    g.fillRoundedRectangle (meterArea_.toFloat(), 3.0f);
    const float db = juce::Decibels::gainToDecibels (meter_, -60.0f);
    g.setColour (db > -1.0f ? juce::Colour (0xfff04438) : juce::Colour (0xff17b26a));
    g.fillRoundedRectangle (meterArea_.toFloat().withWidth ((float) meterArea_.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)), 3.0f);
}

void MainComponent::resized()
{
    auto area = getLocalBounds().reduced (20);
    beatArea_ = area.removeFromTop (14);
    area.removeFromTop (14);

    auto padRow = area.removeFromTop (190);
    auto learnRow = area.removeFromTop (38).withTrimmedTop (8);
    auto releaseRow = area.removeFromTop (30);
    const int gap = 12, width = (padRow.getWidth() - 3 * gap) / 4;
    for (int i = 0; i < MultiLooper::kNumTracks; ++i)
    {
        const int x = padRow.getX() + i * (width + gap);
        pads_[i]->setBounds (x, padRow.getY(), width, padRow.getHeight());
        learnButtons_[i]->setBounds (x, learnRow.getY(), width, learnRow.getHeight());
        releaseToggles_[i]->setBounds (x, releaseRow.getY(), width, releaseRow.getHeight());
    }

    area.removeFromTop (16);
    auto bottom = area.removeFromBottom (48);
    audioLabel_.setBounds (bottom.removeFromTop (24));
    midiLabel_.setBounds (bottom);
    meterArea_ = area.removeFromBottom (18).withHeight (8);

    auto left = area.removeFromLeft (area.getWidth() / 2 - 10);
    area.removeFromLeft (20);

    auto row = left.removeFromTop (30);
    mode_.setBounds (row.removeFromLeft (row.getWidth() - 90));
    beats_.setBounds (row.withTrimmedLeft (10));
    left.removeFromTop (8);
    const auto place = [] (juce::Rectangle<int>& column, juce::Label& label, juce::Slider& s)
    {
        auto r = column.removeFromTop (30);
        label.setBounds (r.removeFromLeft (140));
        s.setBounds (r);
        column.removeFromTop (8);
    };
    place (left, bpmLabel_, bpm_);
    click_.setBounds (left.removeFromTop (28));
    monitor_.setBounds (left.removeFromTop (28));

    place (area, clickLabel_, clickLevel_);
    place (area, loopLabel_, loopLevel_);
    place (area, latencyLabel_, latency_);
    row = area.removeFromTop (32);
    clearAll_.setBounds (row.removeFromLeft (row.getWidth() / 2 - 5));
    audio_.setBounds (row.withTrimmedLeft (10));
    area.removeFromTop (8);
    row = area.removeFromTop (32);
    const int third = (row.getWidth() - 20) / 3;
    save_.setBounds (row.removeFromLeft (third));
    row.removeFromLeft (10);
    open_.setBounds (row.removeFromLeft (third));
    showSaved_.setBounds (row.withTrimmedLeft (10));
    saveLabel_.setBounds (left.withTrimmedTop (10).removeFromTop (44));
}
