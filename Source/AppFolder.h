/*
    AppFolder.h - where settings, the plugin list and the log are kept.

      Linux     ~/.config/digitakt-editor
      macOS     ~/Library/Application Support/digitakt-editor
      Windows   %APPDATA%\digitakt-editor
*/

#pragma once

#include <juce_core/juce_core.h>

inline juce::File appFolder()
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile ("Application Support");
   #endif
    return base.getChildFile ("digitakt-editor");
}
