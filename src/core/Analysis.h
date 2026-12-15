#pragma once
#include "Percussion.h"
#include "Instruments.h"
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

inline constexpr int frequencyBands=41, panColumns=21;
using BandPowers = std::array<float,frequencyBands>;

// Contributions to one measured object before its spectrum is collapsed
// to quarter octaves. Shared across the seek history and scan examples.
struct Contribution { float hz, pan, power; float share=1; };
using Contributions=std::vector<Contribution>;

struct Object {
    int id{};
    int trebleSide{}; // -1/+1 for a connected directional treble region
    float left{}, right{}, pan{}, centreHz{}, peakHz{}, lowHz{}, highHz{};
    float levelDb{}, relativeDb{}, coherence{}, sideFraction{};
    float directPower{}, reflectedPower{}, delayedEvidence{};
    float lowFraction{}, highFraction{}, lowLoss{}, highLoss{};
    float confidence{}, presence{1.0f};
    bool releasing{};
    bool guide{}; // Locator from an example or last observation, without a live level
    float rmsDbfs{-120}, belowLoudestDb{-120};
    std::optional<MeterLevels> displayMeter; // ballistics for the bar, separate from the inspector reading
    float fundamentalHz{}, peakShare{};
    int previousInstrument=-1; // display hysteresis for a confirmed match
    InstrumentScores instrumentScores{};
    BandPowers spectrum{}; // assigned PCM power per quarter octave, centred on 20 * 2^(band/4) Hz
    float sideRegisterDb{-120}; // recent same-side register reference for directional energy
    float registerDb{-120}; // level relative to the strongest recent group in the same register
    std::shared_ptr<const Contributions> bins;
    float confirmedDb{-120}; // minimum sustained relative level within the lookahead window
};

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
float levelFraction(const Object&, float rangeDb, std::optional<float> fixedReferenceDbfs = {});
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
