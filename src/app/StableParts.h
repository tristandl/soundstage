#pragma once
#include "SongParts.h"
#include <deque>

// A part keeps its identity between phrases. Its geometry and envelope follow
// measured sound on the playback clock, including the pre-roll after a seek.
class StableParts {
public:
    void reset();
    std::vector<stage::Object> boxes(const SongParts&,const std::deque<stage::Frame>& history,
        std::int64_t sample,double rate,float holdSeconds,int limit,int selectedPart,float motionSeconds=.32f,float coverage=.8f,
        bool showAll=false,const PartMonitor& monitor={});
    const auto& meters() const { return levels; }
private:
    struct Activity {
        std::optional<std::int64_t> lastHit;
        stage::Object shape;
        std::optional<stage::Object> example;
        stage::MeterLevels meter{-120,-120};
        bool visible{};
    };
    std::optional<std::int64_t> previous;
    std::vector<Activity> activity;
    std::vector<float> levels;
};
