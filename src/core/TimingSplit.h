#pragma once
#include "Analysis.h"
#include <functional>

namespace stage {
// Two recurring spectra and one relative activation per short interval.
// Store time in source seconds. The same choice then applies to playback at
// another device rate, a seek, an export, and a measurement on stage.
struct TimingSplit {
    using Spectrum=std::array<float,161>; // sixteenth octaves above 20 Hz
    Spectrum a{},b{};
    double step{};
    std::array<double,2> example{};
    std::vector<std::uint8_t> balance;

    float activity(double seconds) const;
    float share(float hz,float activityA) const;
    static void accumulate(Spectrum&,const Contributions&);
};
struct TimingChoice {
    std::shared_ptr<const TimingSplit> model;
    bool second{};
    bool operator==(const TimingChoice&) const = default;
};
struct TimingResult {
    std::shared_ptr<const TimingSplit> model;
    std::vector<std::array<float,2>> levels;
    double comparison{};
    std::array<double,2> focus{};
};
// The input holds short-time power measurements of the selected solo.
TimingResult learnTiming(std::vector<TimingSplit::Spectrum> power,double step,
                         const std::function<bool()>& cancelled);
}
