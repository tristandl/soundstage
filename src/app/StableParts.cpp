#include "StableParts.h"
#include <algorithm>
#include <cmath>

void StableParts::reset() {
    previous.reset();
    activity.clear();
}

std::vector<stage::Object> StableParts::boxes(const PartNames& parts,const std::deque<stage::Frame>& history,
    std::int64_t sample,double rate,float holdSeconds,int limit,int selectedPart) {
    if (!parts.song() || rate<=0 || limit<=0) return {};
    const auto horizon=std::int64_t(std::ceil(holdSeconds*rate));
    if (!previous || sample<*previous || sample-*previous>horizon || int(activity.size())!=parts.size()) {
        activity.assign(size_t(parts.size()),{});
        previous=sample-horizon-1;
    }
    auto first=std::upper_bound(history.begin(),history.end(),*previous,
        [](auto t,const auto& frame){return t<frame.sample;});
    for (;first!=history.end() && first->sample<=sample;++first) {
        for (const auto& o:first->objects) {
            if (o.releasing || o.rmsDbfs<=-80.f) continue;
            const int i=parts.measuredMatch(o,first->sample).index;
            const auto* region=parts.passage(i);
            if (!region) continue;
            // A name can have candidates on both sides of the mix. Illuminate
            // its fixed location only for observations compatible with that spot.
            if (std::abs(o.pan-region->pan)>1.f/3.f ||
                std::abs(std::log2(o.centreHz/region->hz))>.85f) continue;
            auto& a=activity[size_t(i)];
            if (a.lastHit==first->sample && a.level.absoluteDb>=o.rmsDbfs) continue;
            const auto dt=a.lastHit ? (first->sample-*a.lastHit)/rate : holdSeconds;
            const float fall=float(42*dt/holdSeconds);
            a.meter={std::max(o.rmsDbfs,a.meter.absoluteDb-fall),
                     std::max(o.belowLoudestDb,a.meter.relativeDb-fall)};
            a.level={o.rmsDbfs,o.belowLoudestDb};
            a.lastHit=first->sample;
        }
    }
    // An empty history can also mean pre-roll has not arrived yet. Permit a
    // second call at the same paused position to pick up the new measurements.
    if (!history.empty()) previous=std::min(sample,history.back().sample);
    std::vector<stage::Object> result;
    for (int i=0;i<parts.size();++i) {
        const auto* r=parts.passage(i);
        if (!r) continue;
        if (int(result.size())==limit && i!=selectedPart) continue;
        auto box=r->passage;
        box.id=i+1;
        const auto& a=activity[size_t(i)];
        const auto age=a.lastHit ? sample-*a.lastHit : horizon+1;
        const bool now=age==0;
        box.releasing=age>=horizon;
        box.rmsDbfs=now ? a.level.absoluteDb : -120.f;
        box.belowLoudestDb=now ? a.level.relativeDb : -120.f;
        const float fall=42.f*float(std::min(age,horizon))/float(horizon);
        box.displayMeter=stage::MeterLevels{std::max(-120.f,a.meter.absoluteDb-fall),
                                            std::max(-120.f,a.meter.relativeDb-fall)};
        if (int(result.size())==limit) result.back()=box;
        else result.push_back(box);
    }
    return result;
}
