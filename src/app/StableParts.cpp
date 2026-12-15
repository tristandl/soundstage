#include "StableParts.h"
#include "../core/DisplayScene.h"
#include <algorithm>
#include <cmath>

void StableParts::reset() {
    previous.reset();
    activity.clear(); levels.clear();
}

std::vector<stage::Object> StableParts::boxes(const SongParts& map,const std::deque<stage::Frame>& history,
    std::int64_t sample,double rate,float holdSeconds,int limit,int selectedPart,float motionSeconds,float coverage,
    bool showAll,const PartMonitor& monitor) {
    const auto& parts=map.detections();
    levels.assign(size_t(map.size()),0.f);
    if (!parts.song() || rate<=0 || limit<=0) return {};
    const int slots=map.size();
    const auto horizon=std::max<std::int64_t>(1,std::llround(holdSeconds*rate));
    if (!previous || sample<*previous || sample-*previous>horizon || int(activity.size())!=slots) {
        activity.assign(size_t(slots),{});
        previous=sample-horizon-1;
    }
    auto first=std::upper_bound(history.begin(),history.end(),*previous,
        [](auto t,const auto& frame){return t<frame.sample;});
    std::vector<const stage::Object*> strongest(size_t(parts.size()),nullptr);
    for (;first!=history.end() && first->sample<=sample;++first) {
        std::fill(strongest.begin(),strongest.end(),nullptr);
        for (const auto& o:first->objects) {
            if (o.releasing || o.rmsDbfs<=-80.f) continue;
            const int i=parts.measuredMatch(o,first->sample).index;
            if (i<0) continue;
            auto& best=strongest[size_t(i)];
            if (!best || o.rmsDbfs>best->rmsDbfs) best=&o;
        }
        for (size_t i=0;i<activity.size();++i) {
            if (!map.visible(int(i))) continue;
            auto& a=activity[i];
            const auto clock=std::max(0.,first->sample/rate);
            if (a.lastHit && map.crossesEdit(int(i),*a.lastHit/rate,clock)) a={};
            const auto observed=map.measure(int(i),strongest,coverage,std::max(0.,first->energySample/rate),clock);
            if (!observed) continue;
            const auto& measured=*observed;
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
        auto& a=activity[i];
        // Don't hold a box or smooth its old spectrum past a local edit,
        // even when there was no new observation on the boundary.
        if (a.lastHit && map.crossesEdit(int(i),*a.lastHit/rate,sample/rate)) a={};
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
        // The parts list includes quiet candidates outside the stage limit.
        levels[i]=(.14f+.86f*stage::levelFraction(box,50.f))*box.presence;
        result.push_back(box);
    }
    // Prefer a selected part while audible. Otherwise rank by current level,
    // prominence in the part's own register, and a small continuity bonus.
    if (!showAll && int(result.size())>limit) {
        auto priority=[&](const stage::Object& box) {
            if (box.id-1==selectedPart) return 100.f;
            const auto i=size_t(box.id-1);
            const auto& a=activity[i];
            // Let a quiet rhythmic part keep its place through brief gaps
            // even as its meter releases between beats.
            const float gap=float(sample-*a.lastHit)/float(horizon);
            const float level=a.meter.absoluteDb-42.f*std::max(0.f,gap-.16f);
            return map.priority(int(i),level)+(a.visible ? 6.f : 0.f);
        };
        std::stable_sort(result.begin(),result.end(),[&](const auto& a,const auto& b){return priority(a)>priority(b);});
        // Auditioning a sound always keeps it on the stage.
        result.erase(std::remove_if(result.begin()+limit,result.end(),[&](auto& o){
            return !monitor.contains(o.id-1);
        }),result.end());
        std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    }
    for (auto& a:activity) a.visible=false;
    for (auto& box:result) {
        activity[size_t(box.id-1)].visible=true;
        if ((showAll || selectedPart==box.id-1 || monitor.contains(box.id-1)) && box.presence<.2f)
            box.guide=true;
    }
    // A spectral mask can still be useful in a gap in object tracking.
    // Draw its location without inventing activity or feeding the meters.
    for (int i=0;i<slots;++i) {
        auto& a=activity[size_t(i)];
        if (a.visible || !map.visible(i)) continue;
        if (!showAll && !monitor.contains(i) && selectedPart!=i &&
            map.status(i,sample/rate)!=SongParts::Status::assigned) continue;
        if (!a.lastHit && !a.example) a.example=map.example(i).value_or(map.passage(i)->passage);
        auto& guide=result.emplace_back(a.lastHit ? a.shape : *a.example);
        guide.id=i+1;
        guide.guide=true;
    }
    for (auto& box:result) if (box.guide) {
        box.releasing=true;
        box.presence=1;
        box.rmsDbfs=box.belowLoudestDb=-120.f;
        box.displayMeter=stage::MeterLevels{-120.f,-120.f};
        levels[size_t(box.id-1)]=0;
    }
    return result;
}
