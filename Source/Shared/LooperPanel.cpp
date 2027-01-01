#include "LooperPanel.h"

const char* looperBuildInfo(); // BuildInfo.cpp

namespace
{
    using State = MultiLooper::State;

    juce::String pl (const char* text) { return juce::String::fromUTF8 (text); }

    constexpr double kSilenceDb = -40.0; // lewy koniec suwaka kanału = cisza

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
    g.drawText (looper_.isHeld (index_) ? (hosted_ ? pl ("CZEKA NA PLAY") : juce::String ("PAUZA")) : nameFor (state), getLocalBounds().removeFromBottom (78).removeFromTop (22), juce::Justification::centred);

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

LooperPanel::LooperPanel (LooperCore& core, Options options)
    : core_ (core), options_ (std::move (options))
{
    auto& settings = core_.looper.settings;

    for (int i = 0; i < MultiLooper::kNumTracks; ++i)
    {
        addAndMakeVisible (pads_.add (new PadComponent (core_.looper, i, options_.hosted)));

        auto* level = trackLevels_.add (new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight));
        level->setTextBoxStyle (juce::Slider::TextBoxRight, false, 66, 22);
        level->setRange (kSilenceDb, 6.0, 0.5);
        level->setSkewFactorFromMidPoint (-10.0);
        level->setDoubleClickReturnValue (true, 0.0);
        level->textFromValueFunction = [] (double db)
        {
            return db <= kSilenceDb ? pl ("cisza") : (db > 0.0 ? "+" : "") + juce::String (db, 1) + " dB";
        };
        level->valueFromTextFunction = [] (const juce::String& text)
        {
            return text.trim().startsWithIgnoreCase ("c") ? kSilenceDb : text.replaceCharacter (',', '.').getDoubleValue();
        };
        level->onValueChange = [&settings, i, level]
        {
            settings.trackLevels[(size_t) i] = juce::Decibels::decibelsToGain ((float) level->getValue(), (float) kSilenceDb);
        };
        level->updateText();
        addAndMakeVisible (level);

        auto* learn = learnButtons_.add (new juce::TextButton);
        learn->onClick = [this, i] { core_.toggleLearn (i); };
        addAndMakeVisible (learn);

        auto* release = releaseToggles_.add (new juce::ToggleButton (pl ("Pomiń puszczenie")));
        release->setTooltip (pl ("Włącz, jeśli pedał wysyła ten sam komunikat przy naciśnięciu i puszczeniu"));
        release->onClick = [this, i, release] { core_.setSendsRelease (i, release->getToggleState()); };
        addAndMakeVisible (release);
    }

    mode_.addItem (options_.hosted ? "Do tempa projektu" : "Do metronomu", 1);
    mode_.addItem (pl ("Free (A wyznacza długość)"), 2);
    mode_.onChange = [this, &settings] { settings.freeMode = mode_.getSelectedId() == 2; };
    beats_.onChange = [this, &settings]
    {
        settings.beatsPerBar = beats_.getSelectedId();
        settings.beatUnit = 4;
    };
    for (int b : { 2, 3, 4, 5, 6, 7 })
        beats_.addItem (juce::String (b) + "/4", b);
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
    if (options_.hosted)
        slider (bpm_, bpmLabel_, "Tempo", 20, 500, 0.1, " BPM");
    else
        slider (bpm_, bpmLabel_, "Tempo", 40, 240, 1, " BPM");
    slider (clickLevel_, clickLabel_, pl ("Głośność metronomu"), 0, 100, 1, " %");
    slider (loopLevel_, loopLabel_, pl ("Głośność loopów"), 0, 100, 1, " %");
    slider (latency_, latencyLabel_, "Korekta latencji", -100, 200, 1, " ms");
    bpm_.onValueChange = [this, &settings]
    {
        if (core_.looper.isRunning())
            requestTempo (bpm_.getValue(), pendingTempo_ ? pendingTempo_->tape : settings.tape.load());
        else
            settings.bpm = bpm_.getValue();
    };
    tape_.onClick = [this, &settings]
    {
        if (pendingTempo_ || core_.looper.isTempoChanged())
            requestTempo (pendingTempo_ ? pendingTempo_->bpm : core_.looper.getGrid().bpm, tape_.getToggleState());
        else
            settings.tape = tape_.getToggleState(); // loopy grają w swoim tempie, nie ma czego przeliczać
    };
    tape_.setTooltip (pl ("Zmiana tempa loopów zmienia też wysokość dźwięku, jak na magnetofonie"));
    clickLevel_.onValueChange = [this, &settings] { settings.clickLevel = (float) clickLevel_.getValue() / 100.0f; };
    loopLevel_.onValueChange = [this, &settings] { settings.loopLevel = (float) loopLevel_.getValue() / 100.0f; };
    latency_.onValueChange = [this] { core_.latencyMs = latency_.getValue(); core_.updateLatency(); };

    click_.onClick = [this, &settings] { settings.clickOn = click_.getToggleState(); };
    monitor_.onClick = [this, &settings] { settings.monitor = monitor_.getToggleState(); };
    stereo_.onClick = [this] { core_.stereoInput = stereo_.getToggleState(); };
    clearAll_.onClick = [this] { core_.looper.clearAll(); };
    audio_.onClick = [this] { if (options_.showAudioSettings) options_.showAudioSettings(); };
    save_.onClick = [this] { saveAndReport(); };
    open_.onClick = [this] { chooseSession(); };
    showSaved_.onClick = []
    {
        LooperCore::sessionsFolder().createDirectory();
        LooperCore::sessionsFolder().startAsProcess();
    };

    for (auto* c : std::initializer_list<juce::Component*> { &click_, &monitor_, &clearAll_, &audioLabel_, &midiLabel_,
                                                              &save_, &open_, &showSaved_, &messageLabel_, &versionLabel_ })
        addAndMakeVisible (c);
    if (! options_.hosted)
    {
        addAndMakeVisible (audio_);
        addAndMakeVisible (stereo_);
        addAndMakeVisible (tape_);
    }

    versionLabel_.setText (looperBuildInfo(), juce::dontSendNotification);
    versionLabel_.setFont (juce::FontOptions (12.0f));
    versionLabel_.setColour (juce::Label::textColourId, juce::Colour (0xff98a2b3));
    versionLabel_.setJustificationType (juce::Justification::centredRight);
    setSize (820, 634);
    setWantsKeyboardFocus (true);
    refresh();
    startTimerHz (30);
}

// Okno tylko pokazuje stan: mogą go zmienić też DAW, otwarta sesja i pedał.
void LooperPanel::refresh()
{
    const auto quiet = juce::dontSendNotification;
    auto& looper = core_.looper;
    auto& settings = looper.settings;
    core_.updateLatency();

    applyPendingTempo();
    if (! juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::spaceKey))
        spaceDown_ = false;

    const bool running = looper.isRunning();
    const bool retimable = looper.canChangeTempo() && ! options_.hosted;
    const bool freeMode = settings.freeMode;
    mode_.setSelectedId (freeMode ? 2 : 1, quiet);
    if (settings.beatUnit.load() == 4 && beats_.indexOfItemId (settings.beatsPerBar.load()) >= 0)
        beats_.setSelectedId (settings.beatsPerBar.load(), quiet);
    else
        beats_.setText (juce::String (settings.beatsPerBar.load()) + "/" + juce::String (settings.beatUnit.load()), quiet);
    if (! pendingTempo_)
    {
        bpm_.setValue (settings.bpm.load(), quiet);
        tape_.setToggleState (settings.tape, quiet);
    }
    clickLevel_.setValue (settings.clickLevel.load() * 100.0, quiet);
    loopLevel_.setValue (settings.loopLevel.load() * 100.0, quiet);
    latency_.setValue (core_.latencyMs.load(), quiet);
    click_.setToggleState (settings.clickOn, quiet);
    monitor_.setToggleState (settings.monitor, quiet);
    stereo_.setToggleState (core_.stereoInput, quiet);

    mode_.setEnabled (! running);
    beats_.setEnabled (! running && ! freeMode && ! options_.hosted);
    bpm_.setEnabled ((! running || retimable) && ! freeMode && ! options_.hosted);
    tape_.setEnabled ((! running || retimable) && ! freeMode);

    const bool any = looper.hasFinishedLoop();
    const bool saved = any && core_.isSaved();
    save_.setEnabled (any && ! saved);
    save_.setButtonText (saved ? pl ("Zapisano ✓") : "Zapisz loopy");

    const int learning = core_.learningPad();
    for (int i = 0; i < PadMapper::kNumPads; ++i)
    {
        const auto pad = core_.getPad (i);
        const int kind = pad.binding.status & 0xF0;
        const auto text = kind == 0xB0 ? "CC " + juce::String (pad.binding.number) + " = " + juce::String (pad.binding.value)
                        : kind == 0x90 ? "Nuta " + juce::String (pad.binding.number)
                        : kind == 0xC0 ? "PC " + juce::String (pad.binding.number)
                                       : juce::String ("brak");
        learnButtons_[i]->setButtonText (learning == i ? pl ("Naciśnij pedał…") : "MIDI: " + text);
        releaseToggles_[i]->setToggleState (pad.sendsRelease, quiet);
        trackLevels_[i]->setValue (juce::Decibels::gainToDecibels (settings.trackLevels[(size_t) i].load(), (float) kSilenceDb), quiet);
    }

    const auto names = core_.midiNames();
    midiLabel_.setText ("MIDI: " + (names.isEmpty() ? (options_.hosted ? pl ("z portu DAW") : pl ("brak urządzeń")) : names.joinIntoString (", "))
                            + "   |   ostatni komunikat: " + core_.lastMidi(), quiet);
    audioLabel_.setText (options_.audioStatus ? options_.audioStatus() : juce::String(), quiet);
    messageLabel_.setText (core_.message, quiet);

    meter_ = juce::jmax (inputPeak.exchange (0.0f), meter_ * 0.85f);
    for (auto* pad : pads_)
        pad->repaint();
    repaint (beatArea_);
    repaint (meterArea_);
}

void LooperPanel::requestTempo (double bpm, bool tape)
{
    pendingTempo_ = PendingTempo { bpm, tape, juce::Time::getMillisecondCounter() + 300 };
}

void LooperPanel::applyPendingTempo()
{
    if (! pendingTempo_)
        return;

    if (! core_.looper.canChangeTempo()) // w międzyczasie ruszyło nagrywanie albo loopy wyczyszczono
    {
        if (! core_.looper.isRunning())
        {
            core_.looper.settings.bpm = pendingTempo_->bpm;
            core_.looper.settings.tape = pendingTempo_->tape;
        }
        pendingTempo_.reset();
        return;
    }

    if (bpm_.isMouseButtonDown (true) || juce::Time::getMillisecondCounter() < pendingTempo_->due)
        return;

    const auto pending = *pendingTempo_;
    pendingTempo_.reset();
    if (std::abs (pending.bpm - core_.looper.getGrid().bpm) > 0.001 || pending.tape != core_.looper.settings.tape)
        core_.changeTempo (pending.bpm, pending.tape);
}

void LooperPanel::saveAndReport()
{
    const bool ok = core_.saveLoops (LooperCore::sessionsFolder());
    refresh();

    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon)
                                      .withTitle (ok ? pl ("Loopy zapisane") : pl ("Nie zapisano loopów"))
                                      .withMessage (core_.message)
                                      .withButton ("OK")
                                      .withAssociatedComponent (this),
                                  nullptr);
}

void LooperPanel::chooseSession()
{
    LooperCore::sessionsFolder().createDirectory();
    chooser_ = std::make_unique<juce::FileChooser> (pl ("Wybierz folder z zapisanymi loopami"), LooperCore::sessionsFolder(), "*.json");

    using Flags = juce::FileBrowserComponent;
    chooser_->launchAsync (Flags::openMode | Flags::canSelectFiles | Flags::canSelectDirectories, [this] (const juce::FileChooser& chooser)
    {
        const auto chosen = chooser.getResult();
        if (chosen == juce::File())
            return;

        const auto folder = chosen.isDirectory() ? chosen : chosen.getParentDirectory();
        juce::Component::SafePointer<LooperPanel> safe (this);
        const auto open = [safe, folder]
        {
            if (safe != nullptr)
                safe->core_.openLoops (folder);
        };

        if (! core_.looper.isRunning())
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

bool LooperPanel::keyPressed (const juce::KeyPress& key)
{
    const auto modifiers = key.getModifiers();
    if (modifiers.isCommandDown() || modifiers.isCtrlDown() || modifiers.isAltDown())
        return false;

    if (key.isKeyCode (juce::KeyPress::spaceKey))
    {
        if (options_.hosted) // w DAW spacja steruje projektem, a loopy idą za nim
            return false;
        if (! spaceDown_) // przytrzymany klawisz się powtarza
        {
            if (core_.looper.isRecording())
                core_.message = pl ("Spacja zadziała po zakończeniu nagrywania.");
            core_.looper.toggleAll();
        }
        spaceDown_ = true;
        return true;
    }

    if (juce::CharacterFunctions::toLowerCase (key.getTextCharacter()) != 'm')
        return false;

    core_.looper.settings.clickOn = ! core_.looper.settings.clickOn.load();
    refresh();
    return true;
}

void LooperPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff101828));

    const int count = juce::jmax (1, core_.looper.settings.beatsPerBar.load());
    const int beat = core_.looper.getBeat();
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

void LooperPanel::resized()
{
    auto area = getLocalBounds().reduced (20);
    beatArea_ = area.removeFromTop (14);
    area.removeFromTop (14);

    auto padRow = area.removeFromTop (190);
    auto levelRow = area.removeFromTop (34).withTrimmedTop (8);
    auto learnRow = area.removeFromTop (38).withTrimmedTop (8);
    auto releaseRow = area.removeFromTop (30);
    const int gap = 12, width = (padRow.getWidth() - 3 * gap) / 4;
    for (int i = 0; i < MultiLooper::kNumTracks; ++i)
    {
        const int x = padRow.getX() + i * (width + gap);
        pads_[i]->setBounds (x, padRow.getY(), width, padRow.getHeight());
        trackLevels_[i]->setBounds (x, levelRow.getY(), width, levelRow.getHeight());
        learnButtons_[i]->setBounds (x, learnRow.getY(), width, learnRow.getHeight());
        releaseToggles_[i]->setBounds (x, releaseRow.getY(), width, releaseRow.getHeight());
    }

    area.removeFromTop (16);
    auto bottom = area.removeFromBottom (48);
    auto audioRow = bottom.removeFromTop (24);
    versionLabel_.setBounds (audioRow.removeFromRight (260));
    audioLabel_.setBounds (audioRow);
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
    row = left.removeFromTop (28);
    click_.setBounds (row.removeFromLeft (row.getWidth() / 2));
    tape_.setBounds (row);
    row = left.removeFromTop (28);
    monitor_.setBounds (row.removeFromLeft (row.getWidth() / 2));
    stereo_.setBounds (row);

    place (area, clickLabel_, clickLevel_);
    place (area, loopLabel_, loopLevel_);
    place (area, latencyLabel_, latency_);
    row = area.removeFromTop (32);
    clearAll_.setBounds (options_.hosted ? row : row.removeFromLeft (row.getWidth() / 2 - 5));
    audio_.setBounds (row.withTrimmedLeft (10));
    area.removeFromTop (8);
    row = area.removeFromTop (32);
    const int third = (row.getWidth() - 20) / 3;
    save_.setBounds (row.removeFromLeft (third));
    row.removeFromLeft (10);
    open_.setBounds (row.removeFromLeft (third));
    showSaved_.setBounds (row.withTrimmedLeft (10));
    messageLabel_.setBounds (left.withTrimmedTop (10).removeFromTop (44));
}
