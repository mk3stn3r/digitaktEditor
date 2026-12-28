/*
    PluginWindow.h - the window around an instrument's own interface.

    On Linux the frame is drawn here and not by the desktop. That way the title
    bar with its minimise and close buttons is there under every window manager,
    also under those that give a window no frame, and inside a DAW. macOS and
    Windows always give one, so there it is theirs.
*/

#pragma once

#include <functional>
#include <optional>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

class PluginWindow : public juce::DocumentWindow
{
public:
   #if JUCE_LINUX || JUCE_BSD
    static constexpr bool ownFrame = true;
   #else
    static constexpr bool ownFrame = false;
   #endif

    /** `wanted` is where its top left corner goes, if it has been open before. */
    PluginWindow (juce::AudioProcessor& p, const juce::String& title, bool forceGeneric,
                  std::optional<juce::Point<int>> wanted = {})
        : DocumentWindow (title, juce::Colour (0xff2a2e35), minimiseButton | closeButton, false)
    {
        setLookAndFeel (&frame);
        setUsingNativeTitleBar (! ownFrame);
        setTitleBarHeight (26);
        setDropShadowEnabled (false);       // on X11 that is four more windows

        juce::AudioProcessorEditor* editor = nullptr;
        if (! forceGeneric) editor = p.createEditorIfNeeded();
        native = editor != nullptr;
        if (! native) editor = new juce::GenericAudioProcessorEditor (p);

        // `true` makes the window adopt the editor's own size. That size is
        // the plugin's business, not ours.
        const bool canResize = ! native || editor->isResizable();
        setResizable (canResize, false);
        setContentOwned (editor, true);

        // Never force a minimum: only rescue a genuinely degenerate size,
        // which would otherwise be a zero to divide by.
        if (editor->getWidth() <= 0 || editor->getHeight() <= 0) editor->setSize (400, 200);

        place (wanted);
        addToDesktop();

        // Only make the window resizable if the editor actually is. A
        // non-resizable VST3 view that gets resized anyway is told its
        // dimensions are something it never agreed to, and plugins do layout
        // arithmetic on those numbers.
        if (canResize)
            if (auto* c = editor->getConstrainer())
            {
                // The limits are for the window with its frame, whoever draws it.
                const auto border = getContentComponentBorder();
                int w = border.getLeftAndRight(), h = border.getTopAndBottom();
                if (auto* peer = getPeer(); peer != nullptr && ! ownFrame)
                    if (const auto outer = peer->getFrameSizeIfPresent())
                    {
                        w += outer->getLeftAndRight();
                        h += outer->getTopAndBottom();
                    }
                setResizeLimits (juce::jmax (1, c->getMinimumWidth()) + w,
                                 juce::jmax (1, c->getMinimumHeight()) + h,
                                 juce::jmax (1, c->getMaximumWidth()) + w,
                                 juce::jmax (1, c->getMaximumHeight()) + h);
            }

        setVisible (true);
        toFront (true);
    }

    ~PluginWindow() override { setLookAndFeel (nullptr); }

    /** False when it shows the plain list of parameters. */
    bool isNative() const { return native; }

    /** Called for the close button. Delete the window later, not inside it.
        Closing destroys the editor, which is what tells the plugin that it is
        gone; one that is merely invisible still counts as open. */
    std::function<void()> onClose;
    std::function<void()> onMinimise;

    void closeButtonPressed() override { if (onClose) onClose(); }

    void minimisationStateChanged (bool now) override
    {
        DocumentWindow::minimisationStateChanged (now);
        if (onMinimise) onMinimise();
    }

private:
    /** Two plain buttons that can be seen on a dark bar. */
    struct Frame : juce::LookAndFeel_V4
    {
        struct Button : juce::Button
        {
            explicit Button (bool c) : juce::Button (c ? "Close" : "Minimise"), closes (c)
            {
                setTooltip (c ? "Close. The instrument keeps playing" : "Minimise");
            }
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                if (over || down)
                    g.fillAll ((closes ? juce::Colour (0xffc4402f) : juce::Colour (0xff4a515b))
                                   .darker (down ? 0.3f : 0.0f));
                const auto r = getLocalBounds().toFloat()
                                   .withSizeKeepingCentre (10.0f, 10.0f);
                g.setColour (juce::Colour (0xffe6eaef));
                if (closes)
                {
                    g.drawLine ({ r.getTopLeft(), r.getBottomRight() }, 1.8f);
                    g.drawLine ({ r.getBottomLeft(), r.getTopRight() }, 1.8f);
                }
                else g.fillRect (r.withTop (r.getBottom() - 2.0f));
            }
            const bool closes;
        };

        juce::Button* createDocumentWindowButton (int type) override
        {
            return new Button (type == closeButton);
        }

        void positionDocumentWindowButtons (juce::DocumentWindow&, int x, int y, int w, int h,
                                            juce::Button* minimise, juce::Button*, juce::Button* close,
                                            bool) override
        {
            const int each = 34;
            if (close != nullptr)    close->setBounds (x + w - each, y, each, h);
            if (minimise != nullptr) minimise->setBounds (x + w - 2 * each, y, each, h);
        }

        void drawDocumentWindowTitleBar (juce::DocumentWindow& window, juce::Graphics& g,
                                         int w, int h, int, int, const juce::Image*, bool) override
        {
            g.fillAll (window.getBackgroundColour());
            g.setColour (juce::Colour (0xffd8dee6).withAlpha (window.isActiveWindow() ? 1.0f : 0.6f));
            g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            g.drawText (window.getName(), 10, 0, w - 88, h, juce::Justification::centredLeft);
        }
    };

    /** Keeps the title bar within reach: an interface taller than the screen
        loses its lower edge and not the buttons that close it. */
    void place (std::optional<juce::Point<int>> wanted)
    {
        auto& displays = juce::Desktop::getInstance().getDisplays();
        const auto* display = wanted ? displays.getDisplayForPoint (*wanted)
                                     : displays.getPrimaryDisplay();
        if (display == nullptr) { centreWithSize (getWidth(), getHeight()); return; }

        // The system's title bar lies outside of our own bounds.
        const auto area = display->userArea.withTrimmedTop (ownFrame ? 0 : 32);
        auto at = wanted.value_or (juce::Point<int> (area.getCentreX() - getWidth() / 2,
                                                     area.getCentreY() - getHeight() / 2));
        at.x = juce::jmax (area.getX(), juce::jmin (at.x, area.getRight() - getWidth()));
        at.y = juce::jmax (area.getY(), juce::jmin (at.y, area.getBottom() - getHeight()));
        setTopLeftPosition (at);
    }

    Frame frame;
    bool native = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginWindow)
};
