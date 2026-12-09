#pragma once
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
};

struct Object {
    int id{};
    float left{}, right{}, pan{}, centreHz{}, peakHz{}, lowHz{}, highHz{};
    float levelDb{}, relativeDb{}, coherence{}, sideFraction{};
    float directPower{}, reflectedPower{}, delayedEvidence{};
    float lowFraction{}, highFraction{}, lowLoss{}, highLoss{};
    float confidence{}, presence{1.0f};
    bool releasing{};
};

struct Frame {
    std::int64_t sample{};
    std::vector<Object> objects;
};

struct DepthWeights {
    float reflection = 0.65f, delay = 0.20f, level = 0.20f;
    float lowLoss = 0.15f, highLoss = 0.15f;
    bool operator==(const DepthWeights&) const = default;
};

float depth(const Object&, const DepthWeights&);
float opacity(const Object&, float floor, float rangeDb, float curve);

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
