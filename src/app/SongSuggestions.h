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
    Match match(const stage::Object&,const stage::SongIndex&,std::int64_t sample) const;
    const std::vector<Finding>& findings() const { return results; }
private:
    struct Association { int part,region; float score; };
    std::vector<Association> associations;
    std::vector<Finding> results;
};
