#include "SoundSettings.h"

#include <algorithm>
#include <iterator>

namespace
{
    template <size_t N>
    bool contains (const int (&list)[N], int v)
    {
        return std::find (std::begin (list), std::end (list), v) != std::end (list);
    }
}

juce::File SoundSettings::file()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
              .getChildFile ("digitakt-editor").getChildFile ("settings.xml");
}

SoundSettings SoundSettings::load (const juce::File& f, std::unique_ptr<juce::XmlElement>& device)
{
    SoundSettings s;
    device.reset();

    const auto xml = f.existsAsFile() ? juce::XmlDocument::parse (f) : nullptr;
    if (xml == nullptr || ! xml->hasTagName ("SETTINGS")) return s;

    const double gain = xml->getDoubleAttribute ("gain", defaultGain);
    if (gain >= 0.0 && gain <= 2.0) s.gain = (float) gain;

    const int rate = xml->getIntAttribute ("exportRate", s.exportRate);
    if (contains (exportRates, rate)) s.exportRate = rate;

    const int bits = xml->getIntAttribute ("wavBits", s.wavBits);
    if (contains (bitDepths, bits)) s.wavBits = bits;

    s.link = xml->getBoolAttribute ("link", false);
    s.linkStartStop = xml->getBoolAttribute ("linkStartStop", false);

    if (auto* d = xml->getChildByName ("DEVICESETUP"))
        device = std::make_unique<juce::XmlElement> (*d);
    return s;
}

bool SoundSettings::save (const juce::File& f, std::unique_ptr<juce::XmlElement> device) const
{
    juce::XmlElement xml ("SETTINGS");
    xml.setAttribute ("gain", gain);
    xml.setAttribute ("exportRate", exportRate);
    xml.setAttribute ("wavBits", wavBits);
    xml.setAttribute ("link", link);
    xml.setAttribute ("linkStartStop", linkStartStop);
    if (device != nullptr) xml.addChildElement (device.release());

    f.getParentDirectory().createDirectory();
    return xml.writeTo (f);
}
