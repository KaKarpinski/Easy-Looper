#include "MainComponent.h"

class LooperApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Easy Looper"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String&) override { window_ = std::make_unique<Window>(); }
    void shutdown() override { window_.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window final : juce::DocumentWindow
    {
        Window() : DocumentWindow ("Easy Looper", juce::Colour (0xff101828), minimiseButton | closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent, true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

    std::unique_ptr<Window> window_;
};

START_JUCE_APPLICATION (LooperApplication)
