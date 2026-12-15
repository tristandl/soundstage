#pragma once
#include "../core/SpectralSolo.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>

// Capture the masks at the time of the request. The renderer never accesses
// the live player, its playhead, or the mutable editor state.
struct PartExport {
    using Filter=stage::SpectralSolo;
    struct Track {
        juce::String name;
        Filter::Target target;
        Filter::Output output=Filter::Output::stem;
    };
    std::vector<Track> tracks;
    juce::File destination;
    juce::String edits; // Non-empty for a folder of stems with a part layout.
    static juce::String safeName(juce::String);
    juce::Result render(juce::AudioFormatReader&,const std::function<bool(double)>& keepGoing) const;
};
