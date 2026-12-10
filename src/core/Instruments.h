#pragma once
#include <array>
#include <cstddef>

namespace stage {
enum class Instrument { kick, snare, shaker, bass, handDrum, organ };
inline constexpr std::array instrumentNames{"Kick","Snare","Shaker","Bass","Hand drum","Organ"};
using InstrumentScores=std::array<float,instrumentNames.size()>;
inline constexpr int allInstruments=(1<<instrumentNames.size())-1;

// Confidence here is a cue-match score. Require both a good fit and a margin
// over other enabled candidates before displaying a name.
inline int suggestedInstrument(const InstrumentScores& scores,int candidates,int previous=-1) {
    int best=-1;
    float first=0, second=0;
    for (std::size_t i=0;i<scores.size();++i) if (candidates & (1<<i)) {
        if (scores[i]>first) { second=first; first=scores[i]; best=int(i); }
        else second=std::max(second,scores[i]);
    }
    if (previous>=0 && previous<int(scores.size()) && (candidates & (1<<previous))
        && scores[std::size_t(previous)]>=.48f && first-scores[std::size_t(previous)]<.10f) return previous;
    return first>=.60f && first-second>=.075f ? best : -1;
}
}
