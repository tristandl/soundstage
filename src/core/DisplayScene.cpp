#include "DisplayScene.h"
#include "PlaybackTiming.h"
#include <algorithm>
#include <cmath>

namespace stage {
int SceneSettings::objectLimit() const {
    return 2 + int(std::lround(std::clamp(sensitivity,0.f,100.f)*.08f));
}
int SceneSettings::partLimit(int found) const {
    const auto value=std::clamp(sensitivity,0.f,100.f);
    if (value<=50) return 2+int(std::lround(value*.16f));
    return 10+int(std::ceil((value-50)*.02f*std::max(0,found-10)));
}
float SceneSettings::admissionDb() const {
    return -10.f - .32f*std::clamp(sensitivity,0.f,100.f);
}

namespace {
float blendHz(float oldHz, float newHz, float weight) {
    return std::exp2(std::lerp(std::log2(oldHz),std::log2(newHz),weight));
}
float reflectionShare(const Object& o) {
    return o.reflectedPower / std::max(1e-12f,o.directPower+o.reflectedPower);
}
}
Object smoothObject(const Object& old, const Object& measured, float a) {
    Object o = measured;
    o.left = std::lerp(old.left,o.left,a);
    o.right = std::lerp(old.right,o.right,a);
    o.pan = std::lerp(old.pan,o.pan,a);
    o.centreHz = blendHz(old.centreHz,o.centreHz,a);
    o.peakHz = blendHz(old.peakHz,o.peakHz,a);
    for (size_t i=0;i<o.spectrum.size();++i)
        o.spectrum[i]=std::lerp(old.spectrum[i],o.spectrum[i],a);
    for (size_t i=0;i<o.instrumentScores.size();++i)
        o.instrumentScores[i]=std::lerp(old.instrumentScores[i],o.instrumentScores[i],a);
    o.previousInstrument=suggestedInstrument(o.instrumentScores,allInstruments,old.previousInstrument);
    o.lowHz=blendHz(old.lowHz,o.lowHz,a);
    o.highHz=blendHz(old.highHz,o.highHz,a);
    // Smooth the proportion used by the depth mapping independently of level.
    float share = std::lerp(reflectionShare(old),reflectionShare(o),a);
    float total = o.directPower + o.reflectedPower;
    o.reflectedPower = share*total;
    o.directPower = total-o.reflectedPower;
    o.delayedEvidence = std::lerp(old.delayedEvidence,o.delayedEvidence,a);
    o.lowLoss = std::lerp(old.lowLoss,o.lowLoss,a);
    o.highLoss = std::lerp(old.highLoss,o.highLoss,a);
    o.relativeDb = std::lerp(old.relativeDb,o.relativeDb,a);
    return o;
}

Frame DisplayScene::advance(const Frame& input, double rate) {
    if (previousSample && input.sample < *previousSample)
        *this = DisplayScene(settings);
    const double now = input.sample/rate;
    const double dt = previousSample ? (input.sample-*previousSample)/rate : 0.0;
    const bool firstFrame=!previousSample.has_value();
    previousSample = input.sample;
    const double hold = settings.holdSeconds;
    const float threshold = settings.admissionDb();
    const float motion = float(-std::expm1(-dt/settings.motionSeconds));
    if (firstFrame) energy=input.energy;
    else for (size_t i=0;i<energy.size();++i) energy[i]=std::lerp(energy[i],input.energy[i],motion);
    const float attack=float(-std::expm1(-dt/.025));
    const float release=float(-std::expm1(-dt/std::clamp(double(settings.motionSeconds),.10,.60)));
    auto meterStep=[&](float old,float value) { return std::lerp(old,value,value>old ? attack : release); };
    const float level = float(-std::expm1(-dt/.16));
    std::erase_if(tracks,[&](const Track& t) {
        return now-t.lastSeen >= (t.displayId ? hold : .09);
    });

    // Match surviving DSP IDs first. A returning sound with a new DSP ID
    // may reclaim a held bar only when its pan and register both agree.
    // At higher sensitivity a locally strong part can compete with the
    // bass and lead. Bound the boost so a quiet noise floor stays quiet.
    auto prominence=[&](const Object& o) {
        float weight=std::min(1.f,settings.sensitivity*.014f);
        const float lateralWeight=std::clamp((settings.sensitivity-40.f)/45.f,0.f,1.f);
        const float sideLift=std::clamp(o.sideRegisterDb-o.registerDb,0.f,12.f)*lateralWeight;
        float boost=std::clamp(o.registerDb+sideLift-o.relativeDb,0.f,32.f+6.f*lateralWeight)*weight;
        return std::min(0.f,o.relativeDb+boost);
    };
    auto observe = [&](Track& t, const Object& o) {
        auto meter=t.shape.displayMeter;
        t.shape = smoothObject(t.shape,o,motion);
        t.shape.displayMeter=meter;
        t.salience = std::lerp(t.salience,prominence(o),level);
        t.lastSeen = now;
        t.sourceId = o.id;
    };
    for (auto& t : tracks) {
        t.shape.rmsDbfs=-120;
        t.shape.belowLoudestDb=-120;
    }
    std::vector<const Object*> newSources;
    for (const auto& o : input.objects) {
        if (o.releasing || o.levelDb < -78) continue;
        auto found = std::find_if(tracks.begin(),tracks.end(),[&](auto& t){return t.sourceId==o.id;});
        if (found != tracks.end()) {
            found->shape.rmsDbfs=o.rmsDbfs;
            found->shape.belowLoudestDb=o.belowLoudestDb;
            if (prominence(o) >= threshold-4) observe(*found,o);
        } else if (prominence(o) >= threshold) {
            newSources.push_back(&o);
        }
    }
    std::stable_sort(newSources.begin(),newSources.end(),[&](auto* a,auto* b){return prominence(*a)>prominence(*b);});
    for (auto* o : newSources) {
        Track* match = nullptr;
        float best = 1;
        for (auto& t : tracks) {
            if (!t.displayId || t.lastSeen == now || t.shape.trebleSide!=o->trebleSide) continue;
            // A releasing DSP identity is already inaudible and can hand over its bar.
            if (std::any_of(input.objects.begin(),input.objects.end(),
                            [&](const Object& raw){return raw.id==t.sourceId && !raw.releasing;})) continue;
            float cost = std::abs(std::log2(o->centreHz/t.shape.centreHz))/.50f
                       + std::abs(o->pan-t.shape.pan)/.28f;
            if (cost < best) { match = &t; best = cost; }
        }
        if (match) observe(*match,*o);
        else tracks.push_back({*o,o->id,0,now,now,0,prominence(*o)});
    }

    std::vector<Track*> challengers;
    for (auto& t : tracks) {
        const double attack = admissionSeconds(t.salience);
        if (!t.displayId && t.lastSeen==now && (now-t.firstSeen>=attack || t.shape.confirmedDb>=threshold) && t.salience>=threshold)
            challengers.push_back(&t);
    }
    std::stable_sort(challengers.begin(),challengers.end(),[](auto* a,auto* b){return a->salience>b->salience;});
    int occupied = int(std::count_if(tracks.begin(),tracks.end(),[](auto& t){return t.displayId!=0;}));
    for (auto* t : challengers) {
        if (occupied >= settings.objectLimit()) {
            // An incumbent gets a minimum reading time. Afterwards another
            // part must lead by 6 dB, with a gentler barrier as the incumbent fades.
            Track* weakest = nullptr;
            auto separation=[](const Object& a,const Object& b) {
                return std::abs(std::log2(a.centreHz/b.centreHz))/.9f+std::abs(a.pan-b.pan)/.4f;
            };
            auto crowding=[&](const Track& candidate) {
                float nearest=1;
                for (const auto& other : tracks)
                    if (other.displayId && &other!=&candidate)
                        nearest=std::min(nearest,separation(other.shape,candidate.shape));
                return (1-nearest)*14.f*settings.sensitivity*.01f;
            };
            float score = t->salience-crowding(*t)-6.f;
            for (auto& incumbent : tracks) {
                if (!incumbent.displayId || now-incumbent.admitted < hold) continue;
                float sustained = incumbent.salience-crowding(incumbent) - float(12*(now-incumbent.lastSeen)/hold);
                if (sustained < score) { weakest = &incumbent; score = sustained; }
            }
            if (!weakest) continue;
            weakest->displayId = 0;
            weakest->firstSeen = now;
        } else {
            ++occupied;
        }
        const bool idInUse=std::any_of(tracks.begin(),tracks.end(),[&](const Track& other) {
            return other.displayId==t->sourceId;
        });
        t->displayId=idInUse ? nextDisplayId : t->sourceId;
        nextDisplayId=std::max(nextDisplayId,t->displayId+1);
        t->admitted = now;
    }

    Frame result{input.sample,{},input.energySample,energy,input.percussion};
    for (auto& t : tracks) {
        auto& o=t.shape;
        if (!o.displayMeter) o.displayMeter=MeterLevels{o.rmsDbfs,o.belowLoudestDb};
        else if (o.rmsDbfs>-120) {
            auto& m=*o.displayMeter;
            m={meterStep(m.absoluteDb,o.rmsDbfs),meterStep(m.relativeDb,o.belowLoudestDb)};
        }
    }
    for (const auto& t : tracks) {
        if (!t.displayId) continue;
        auto o = t.shape;
        o.id = t.displayId;
        o.releasing = t.lastSeen < now;
        float u = float(std::clamp((now-t.lastSeen)/hold,0.0,1.0));
        // Keep the measured shape and representative level across missed hits.
        // Fade during the final third of the hold.
        u=std::max(0.f,3*u-2.f);
        o.presence = 1-u*u*(3-2*u);
        result.objects.push_back(o);
    }
    return result;
}
}
