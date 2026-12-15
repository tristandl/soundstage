#pragma once
#include "../core/SongIndex.h"
#include <juce_core/juce_core.h>

class SongSuggestions {
public:
    struct Prompt {
        juce::String name;
        std::optional<stage::BandPowers> example;
        float examplePan{};
    };
    struct Finding {
        int region=-1;
        float score{};
        juce::String status;
    };
    struct Match { int index=-1; float score{}; };
    void resolve(const stage::SongIndex&,const std::vector<Prompt>&);
    void includeRegion(int region);
    Match match(const stage::Object&,const stage::SongIndex&,std::int64_t sample) const;
    int foundCount() const { return int(matches.size()); }
    const std::vector<Finding>& findings() const { return results; }
private:
    std::vector<int> matches;
    std::vector<Finding> results;
};
