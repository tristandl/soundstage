#include "StableParts.h"
#include "../core/DisplayScene.h"
#include <algorithm>
#include <cmath>

void StableParts::reset() {
    previous.reset();
    activity.clear();
}

std::vector<stage::Object> StableParts::boxes(const PartNames& parts,const std::deque<stage::Frame>& history,
    std::int64_t sample,double rate,float holdSeconds,int limit,int selectedPart,float motionSeconds) {
    if (!parts.song() || rate<=0 || limit<=0) return {};
    const auto horizon=std::max<std::int64_t>(1,std::llround(holdSeconds*rate));
    if (!previous || sample<*previous || sample-*previous>horizon || int(activity.size())!=parts.size()) {
        activity.assign(size_t(parts.size()),{});
        previous=sample-horizon-1;
    }
    auto first=std::upper_bound(history.begin(),history.end(),*previous,
        [](auto t,const auto& frame){return t<frame.sample;});
    std::vector<const stage::Object*> strongest(activity.size());
    for (;first!=history.end() && first->sample<=sample;++first) {
        std::fill(strongest.begin(),strongest.end(),nullptr);
        for (const auto& o:first->objects) {
            if (o.releasing || o.rmsDbfs<=-80.f) continue;
            const int i=parts.measuredMatch(o,first->sample).index;
            if (i<0) continue;
            auto& best=strongest[size_t(i)];
            if (!best || o.rmsDbfs>best->rmsDbfs) best=&o;
        }
        for (size_t i=0;i<strongest.size();++i) {
            if (!strongest[i]) continue;
            const auto& measured=*strongest[i];
            auto& a=activity[i];
            const auto elapsed=a.lastHit ? first->sample-*a.lastHit : horizon;
            const float dt=float(elapsed/rate);
            const float fall=42.f*dt/holdSeconds;
            if (elapsed>=horizon) {
                a.shape=measured;
                a.meter={measured.rmsDbfs,measured.belowLoudestDb};
            } else {
                // A gap between drum hits is not continuous movement.
                const float weight=-std::expm1(-std::min(dt,.06f)/motionSeconds);
                a.shape=stage::smoothObject(a.shape,measured,weight);
                a.meter={std::max(measured.rmsDbfs,a.meter.absoluteDb-fall),
                         std::max(measured.belowLoudestDb,a.meter.relativeDb-fall)};
            }
            a.lastHit=first->sample;
        }
        previous=first->sample;
    }
    std::vector<stage::Object> result;
    for (size_t i=0;i<activity.size();++i) {
        const auto& a=activity[i];
        if (!a.lastHit || sample-*a.lastHit>=horizon) continue;
        auto box=a.shape;
        box.id=int(i)+1;
        const auto age=sample-*a.lastHit;
        const float fraction=float(age)/float(horizon);
        if (age>0) {
            box.releasing=true;
            box.rmsDbfs=box.belowLoudestDb=-120.f;
            const float fade=std::clamp((fraction-.28f)/.72f,0.f,1.f);
            box.presence=1-fade*fade*(3-2*fade);
        }
        box.displayMeter=stage::MeterLevels{a.meter.absoluteDb-42.f*fraction,a.meter.relativeDb-42.f*fraction};
        result.push_back(box);
    }
    // Prefer a selected part while audible. Otherwise rank by current level,
    // prominence in the part's own register, and a small continuity bonus.
    if (int(result.size())>limit) {
        auto priority=[&](const stage::Object& box) {
            if (box.id-1==selectedPart) return 100.f;
            const auto i=size_t(box.id-1);
            const auto& a=activity[i];
            // Let a quiet rhythmic part keep its place through brief gaps
            // even as its meter releases between beats.
            const float gap=float(sample-*a.lastHit)/float(horizon);
            const float level=a.meter.absoluteDb-42.f*std::max(0.f,gap-.16f);
            const float local=level-parts.passage(int(i))->meanDb;
            return .45f*level+.55f*local+(a.visible ? 6.f : 0.f)+(int(i)<parts.nameCount() ? 3.f : 0.f);
        };
        std::stable_sort(result.begin(),result.end(),[&](const auto& a,const auto& b){return priority(a)>priority(b);});
        result.resize(size_t(limit));
        std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    }
    for (auto& a:activity) a.visible=false;
    for (const auto& box:result) activity[size_t(box.id-1)].visible=true;
    return result;
}
