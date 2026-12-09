#pragma once
#include "Percussion.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace stage {
struct Config {
    int fftSize = 2048;
    int lookaheadMs = 200;
    float coverage = 0.80f;
    float grouping = 1.0f;
    bool operator==(const Config&) const = default;
};

struct MeterLevels { float absoluteDb, relativeDb; };

struct Object {
    int id{};
    int trebleSide{}; // -1/+1 for a connected directional treble region
    float left{}, right{}, pan{}, centreHz{}, peakHz{}, lowHz{}, highHz{};
    float levelDb{}, relativeDb{}, coherence{}, sideFraction{};
    float directPower{}, reflectedPower{}, delayedEvidence{};
    float lowFraction{}, highFraction{}, lowLoss{}, highLoss{};
    float confidence{}, presence{1.0f};
    bool releasing{};
    float rmsDbfs{-120}, belowLoudestDb{-120};
    std::optional<MeterLevels> displayMeter; // ballistics for the bar, separate from the inspector reading
    float registerDb{-120}; // level relative to the strongest recent group in the same register
    float confirmedDb{-120}; // minimum sustained relative level within the lookahead window
};

inline constexpr int frequencyBands=41, panColumns=21;
using StereoEnergy = std::array<float, frequencyBands*panColumns>;
struct Frame {
    std::int64_t sample{};
    std::vector<Object> objects;
    std::int64_t energySample{}; // temporal centroid of the windowed stereo energy
    StereoEnergy energy{}; // linear power, quarter octaves from 20 Hz and pan from -1 to +1
    PercussionPoint percussion{};
};

struct DepthWeights {
    float reflection = 0.65f, delay = 0.20f, level = 0.20f;
    float lowLoss = 0.15f, highLoss = 0.15f;
    bool operator==(const DepthWeights&) const = default;
};

float depth(const Object&, const DepthWeights&);
float opacity(const Object&, float floor, float rangeDb, float curve,
              std::optional<float> fixedReferenceDbfs = {});

// One causal hop in, at most one timestamped frame out. The first input sample
// is firstSample. A frame's timestamp is its exclusive trailing window end.
class Analyser {
public:
    Analyser(double sampleRate, Config, std::int64_t firstSample = 0);
    ~Analyser();
    int hop() const;
    std::optional<Frame> push(const float* left, const float* right);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
