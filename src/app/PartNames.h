#pragma once
#include "SongSuggestions.h"
#include <set>
#include <juce_core/juce_core.h>

class PartNames {
public:
    struct Match {
        int index=-1;
        float score{};
        bool confirmed{};
    };
    PartNames();
    void retainRegions(std::set<int> keys);
    void useSong(std::shared_ptr<const stage::SongIndex>);
    const auto& song() const { return index; }
    const auto& findings() const { return suggestions.findings(); }
    const stage::SongRegion* passage(int part) const;
    juce::StringArray names() const;
    int nameCount() const { return int(parts.size()); }
    int size() const { return nameCount()+discovered.size(); }
    int foundCount() const { return suggestions.foundCount(); }
    const juce::String& name(int i) const {
        return i<nameCount() ? parts.at(size_t(i)).name : discovered[i-nameCount()];
    }
    juce::String label(int i) const { return name(i)+(i<nameCount() ? "?" : ""); }
    void edit(const juce::String& text);
    void assign(juce::String name, const stage::Object&, bool bindTrack);
    void clearTrackIds();
    juce::String assignedName(int track) const;
    Match match(const stage::Object&,std::int64_t sample=-1) const;
    SongSuggestions::Match measuredMatch(const stage::Object& o,std::int64_t sample) const {
        return index ? suggestions.match(o,*index,sample) : SongSuggestions::Match{};
    }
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
    std::shared_ptr<const stage::SongIndex> index;
    SongSuggestions suggestions;
    std::set<int> retained;
    juce::StringArray discovered;
    void resolve();
};
