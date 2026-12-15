#pragma once
#include "SongIndex.h"

namespace stage {
// A selected region contributes its recurring spectral shape and measured
// stereo position. Audio is reconstructed on the playback worker.
class SpectralSolo {
public:
    struct Target {
        BandPowers shape{};
        float pan{},spread{};
        int gainDb{};
        explicit Target(const SongRegion&);
    };
    static constexpr int hop=512;
    static constexpr int latency=3*hop;
    SpectralSolo(double sampleRate,const Target&);
    ~SpectralSolo();

    // Each call consumes and emits one stereo hop. Supply zeroes for the
    // final three hops to emit the complete tail.
    void process(const float* left,const float* right,float* outL,float* outR);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
