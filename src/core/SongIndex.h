#pragma once
#include "Analysis.h"

namespace stage {
// A region describes observations across the file. The passage retains a real
// measured box and sample position, independent of the live track numbering.
struct SongRegion {
    BandPowers shape{};
    InstrumentScores cues{};
    float pan{}, hz{}, tonal{}, voiced{}, sustain{}, bandwidth{}, movement{}, pulse{}, seconds{};
    struct Interval { std::int64_t begin,end; };
    std::vector<Interval> rhythmicPassages;
    Object passage;
    std::int64_t sample{};
};
struct SongIndex { std::vector<SongRegion> regions; };

class SongSurvey {
public:
    explicit SongSurvey(double hopSeconds);
    ~SongSurvey();
    void observe(const Frame&);
    SongIndex finish();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
BandPowers spectralShape(const Object&);
float shapeSimilarity(const BandPowers&,const BandPowers&);
}
