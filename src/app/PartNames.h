#pragma once
#include "../core/Analysis.h"
#include <juce_core/juce_core.h>

class PartNames {
public:
    struct Match {
        int index=-1;
        float score{};
        bool confirmed{};
    };
    PartNames();
    juce::StringArray names() const;
    int size() const { return int(parts.size()); }
    const juce::String& name(int i) const { return parts.at(size_t(i)).name; }
    void edit(const juce::String& text);
    void assign(juce::String name, const stage::Object&, bool bindTrack);
    void clearTrackIds();
    juce::String assignedName(int track) const;
    Match match(const stage::Object&) const;
    juce::var save() const;
    bool restore(const juce::var& list, const juce::var& legacyMask);
private:
    struct Example {
        stage::BandPowers shape{};
        float pan{};
    };
    struct Entry {
        juce::String name;
        int family=-1;
        std::optional<Example> example;
        int track{};
    };
    static std::optional<Example> exampleFor(const stage::Object&);
    static int familyFor(const juce::String&);
    std::vector<Entry> parts;
};
