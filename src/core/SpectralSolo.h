#pragma once
#include "SongIndex.h"
#include "TimingSplit.h"
#include <limits>

namespace stage {
// A selected region contributes its recurring spectral shape and measured
// stereo position. Audio is reconstructed on the playback worker.
class SpectralSolo {
public:
    // A union of independent masks preserves separate stereo positions
    // when several detections belong to the same instrument.
    struct Bounds {
        float low=0, high=20001, left=-1, right=2;
        bool includes(float hz,float pan) const {
            return hz>=low && hz<high && pan>=left && pan<right;
        }
        bool operator==(const Bounds&) const = default;
    };
    // Half-open range on the recording clock. An unbounded end follows
    // the original sound all the way through the last synthesis window.
    struct Span {
        double start=0,end=std::numeric_limits<double>::infinity();
        bool contains(double t) const { return start<=t && t<end; }
        bool operator==(const Span&) const = default;
    };
    struct Mask {
        BandPowers shape{};
        float pan{},spread{};
        Bounds bounds;
        std::shared_ptr<const NoteTimeline> notes;
        int key{};
        bool pitched{};
        TimingChoice timing;
        Span span;
    };
    struct Target {
        std::vector<Mask> masks;
        int gainDb{};
        Target()=default;
        void add(const SongRegion&,Bounds);
        explicit Target(const SongRegion&);
    };
    static constexpr int hop=512;
    static constexpr int latency=3*hop;
    // Only auditioning gets the listening boost and peak protection.
    // Stem and remainder are complementary at the source level.
    enum class Output { audition, stem, remainder };
    SpectralSolo(double sampleRate,const Target&,Output=Output::audition);
    ~SpectralSolo();
    // Set the source position of the first input sample before the first hop.
    void startAt(double seconds);

    // Each call consumes and emits one stereo hop. Supply zeroes for the
    // final three hops to emit the complete tail.
    // The split editor can inspect the power of the selected stereo bins
    // before synthesis and listening gain. Other callers collect nothing.
    void process(const float* left,const float* right,float* outL,float* outR,
                 Contributions* selected=nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
