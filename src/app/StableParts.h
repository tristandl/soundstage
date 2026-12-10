#pragma once
#include "PartNames.h"
#include <deque>

// Each box uses the geometry of the song's representative passage. Only its
// meter changes with playback. Measurements are consumed on the audio clock.
class StableParts {
public:
    void reset();
    std::vector<stage::Object> boxes(const PartNames&,const std::deque<stage::Frame>& history,
        std::int64_t sample,double rate,float holdSeconds,int limit,int selectedPart);
private:
    struct Activity {
        std::optional<std::int64_t> lastHit;
        stage::MeterLevels level{-120,-120},meter{-120,-120};
    };
    std::optional<std::int64_t> previous;
    std::vector<Activity> activity;
};
