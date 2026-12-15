#pragma once
#include "Analysis.h"

namespace stage {
// Keep sustained low notes and resolved harmonic stacks out of the broader
// percussion profiles that often share their register and stereo position.
enum class Texture { general, bassNote, mellow, bright };
Texture textureOf(const Object&);

// A region describes observations across the file. The passage retains a real
// measured box and sample position, independent of the live track numbering.
struct SongRegion {
    int key{}; // scan cell and rhythm variant, independent of the search names
    BandPowers shape{};
    InstrumentScores cues{};
    float pan{}, hz{}, tonal{}, voiced{}, sustain{}, bandwidth{}, movement{}, pulse{}, seconds{};
    Texture texture{};
    float meanDb=-120, consistency{};
    // Short-time energy for comparing whether two bands rise together.
    std::vector<float> envelope;
    struct Interval { std::int64_t begin,end; };
    std::vector<Interval> rhythmicPassages;
    std::vector<Interval> phrases;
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
