#include "MainComponent.h"

MainComponent::MainComponent (bool openDevices)
    : panel_ (core_, { false, [this] { return audioStatus(); }, [this] { showAudioSettings(); } })
{
    properties_.setStorageParameters (LooperCore::propertiesOptions ("Easy Looper"));
    core_.withAudioStopped = [this] (const std::function<void()>& change)
    {
        const bool open = devices_.getCurrentAudioDevice() != nullptr;
        devices_.removeAudioCallback (this);
        change();
        if (open)
            devices_.addAudioCallback (this);
    };

    loadSettings();
    addAndMakeVisible (panel_);
    setSize (panel_.getWidth(), panel_.getHeight());

    if (! openDevices)
        return;

    core_.enableMidi();

    juce::Component::SafePointer<MainComponent> safe (this);
    juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [safe] (bool granted)
    {
        // Pierwsze otwarcie audio potrafi trwać kilka sekund, więc najpierw pokazujemy okno.
        juce::Timer::callAfterDelay (200, [safe, granted]
        {
            if (safe == nullptr)
                return;
            safe->panel_.grabKeyboardFocus();
            const auto saved = safe->properties_.getUserSettings()->getXmlValue ("audio");
            safe->devices_.initialise (granted ? 2 : 0, 2, saved.get(), true);
            safe->devices_.addAudioCallback (safe.getComponent());
        });
    });
}

MainComponent::~MainComponent()
{
    devices_.removeAudioCallback (this);
    saveSettings();
}

void MainComponent::loadSettings()
{
    auto* p = properties_.getUserSettings();
    auto& s = core_.looper.settings;
    s.freeMode = p->getIntValue ("mode", 1) == 2;
    s.beatsPerBar = juce::jlimit (2, 7, p->getIntValue ("beats", 4));
    s.bpm = juce::jlimit (40.0, 240.0, p->getDoubleValue ("bpm", 100.0));
    s.clickLevel = (float) p->getDoubleValue ("clickLevel", 40.0) / 100.0f;
    s.loopLevel = (float) p->getDoubleValue ("loopLevel", 100.0) / 100.0f;
    s.clickOn = p->getBoolValue ("click", true);
    s.tape = p->getBoolValue ("tape", false);
    // Odsłuch celowo zawsze startuje wyłączony: mikrofon + głośniki = sprzężenie.
    core_.loadHardware (*p);
}

void MainComponent::saveSettings()
{
    auto* p = properties_.getUserSettings();
    const auto& s = core_.looper.settings;
    p->setValue ("mode", s.freeMode ? 2 : 1);
    p->setValue ("beats", s.beatsPerBar.load());
    p->setValue ("bpm", s.bpm.load());
    p->setValue ("clickLevel", s.clickLevel.load() * 100.0);
    p->setValue ("loopLevel", s.loopLevel.load() * 100.0);
    p->setValue ("click", s.clickOn.load());
    p->setValue ("tape", s.tape.load());
    core_.saveHardware (*p);

    if (const auto state = devices_.createStateXml())
        p->setValue ("audio", state.get());
    properties_.saveIfNeeded();
}

void MainComponent::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    // Przełączenie np. ze słuchawek na głośniki nie może skasować loopów.
    core_.looper.changeSampleRate (device->getCurrentSampleRate());
    work_.setSize (2, juce::jmax (8192, device->getCurrentBufferSizeSamples()));
    core_.reportedLatency = device->getInputLatencyInSamples() + device->getOutputLatencyInSamples();
}

void MainComponent::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                                      int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;

    const float* first = nullptr;
    const float* second = nullptr;
    for (int c = 0; c < numIn; ++c)
        if (in[c] != nullptr)
            (first == nullptr ? first : second) = in[c];

    const bool stereo = core_.stereoInput && first != nullptr && second != nullptr;

    for (int offset = 0; offset < numSamples;)
    {
        const int n = juce::jmin (numSamples - offset, work_.getNumSamples());
        auto* left = work_.getWritePointer (0);
        auto* right = work_.getWritePointer (1);

        // Bez stereo sumujemy wejścia, żeby gitara z jednego wejścia grała w obu uszach.
        for (int i = 0; i < n; ++i)
        {
            const float a = first != nullptr ? first[offset + i] : 0.0f;
            const float b = second != nullptr ? second[offset + i] : 0.0f;
            left[i] = stereo ? a : a + b;
            right[i] = stereo ? b : a + b;
        }

        const float peak = work_.getMagnitude (0, n);
        if (peak > panel_.inputPeak.load())
            panel_.inputPeak = peak;

        core_.looper.process (left, right, left, right, n);

        if (numOut == 1 && out[0] != nullptr)
            for (int i = 0; i < n; ++i)
                out[0][offset + i] = 0.5f * (left[i] + right[i]);
        else
            for (int c = 0; c < numOut; ++c)
                if (out[c] != nullptr)
                    juce::FloatVectorOperations::copy (out[c] + offset, c % 2 == 0 ? left : right, n);

        offset += n;
    }
}

juce::String MainComponent::audioStatus()
{
    if (auto* device = devices_.getCurrentAudioDevice())
        return "Audio: " + device->getName() + "   |   "
             + juce::String (core_.reportedLatency.load() * 1000.0 / core_.looper.getSampleRate(), 1) + " ms latencji";
    return juce::String::fromUTF8 ("Audio: brak urządzenia");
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
