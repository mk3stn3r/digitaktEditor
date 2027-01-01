/*
    AppIcon.h - the program's icon on its windows.

    On macOS and Windows the system takes it from the program file, see ICON_BIG
    in CMakeLists.txt. X11 wants it from every window.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "AppIconData.h"

/** Once the window is on the screen. */
inline void showAppIcon (juce::Component& window)
{
   #if JUCE_LINUX || JUCE_BSD
    if (auto* peer = window.getPeer())
        peer->setIcon (juce::ImageCache::getFromMemory (appIcon, appIconSize));
   #else
    juce::ignoreUnused (window);
   #endif
}
