#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace stage {
// The device's timestamp identifies the first sample of this output block.
// Some backends only report the delay from submission to the output.
inline bool validOutputTime(double now, double output) {
    return std::isfinite(output) && output>0 && output>=now-.1 && output<=now+2;
}
inline double audibleStreamSeconds(double now, double epoch, double sampleRate,
                                   std::int64_t resumeSample, std::int64_t written) {
    const double end=written/sampleRate;
    if (!std::isfinite(epoch)) return end;
    return std::clamp(now-epoch,std::min(resumeSample/sampleRate,end),end);
}
inline double pictureTime(double audible, double trimMs, double duration) {
    return std::clamp(audible+trimMs*.001,0.0,duration);
}
inline double admissionSeconds(float db) { return db > -6 ? .045 : .105; }
}
