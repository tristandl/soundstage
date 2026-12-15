#pragma once
#include "Analysis.h"

namespace stage {
struct SceneSettings {
    float sensitivity = 50.0f;   // percent
    float holdSeconds = 1.5f;
    float motionSeconds = 0.32f; // exponential time constant
    int objectLimit() const;
    int partLimit(int found) const;
    float admissionDb() const;
    bool operator==(const SceneSettings&) const = default;
};

Object smoothObject(const Object& old,const Object& measured,float amount);

// A listening view over timestamped analysis frames. Advance on the audio
// clock, including during seek pre-roll. A paused clock freezes the scene.
class DisplayScene {
public:
    explicit DisplayScene(SceneSettings settings = {}) : settings(settings) {}
    Frame advance(const Frame& input, double sampleRate);
private:
    struct Track {
        Object shape;
        int sourceId{}, displayId{};
        double firstSeen{}, lastSeen{}, admitted{};
        float salience{};
    };
    SceneSettings settings;
    std::vector<Track> tracks;
    int nextDisplayId=1;
    StereoEnergy energy{};
    std::optional<std::int64_t> previousSample;
};
}
