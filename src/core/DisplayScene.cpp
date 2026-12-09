#include "DisplayScene.h"
#include <algorithm>
#include <cmath>

namespace stage {
int SceneSettings::objectLimit() const {
    return 2 + int(std::lround(std::clamp(sensitivity,0.f,100.f)*.08f));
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
Object smooth(const Object& old, const Object& measured, float a) {
    Object o = measured;
    o.left = std::lerp(old.left,o.left,a);
    o.right = std::lerp(old.right,o.right,a);
    o.pan = std::lerp(old.pan,o.pan,a);
    o.centreHz = blendHz(old.centreHz,o.centreHz,a);
    o.peakHz = blendHz(old.peakHz,o.peakHz,a);
    o.lowHz = blendHz(old.lowHz,o.lowHz,a);
    o.highHz = blendHz(old.highHz,o.highHz,a);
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
}

Frame DisplayScene::advance(const Frame& input, double rate) {
    if (previousSample && input.sample < *previousSample)
        *this = DisplayScene(settings);
    const double now = input.sample/rate;
    const double dt = previousSample ? (input.sample-*previousSample)/rate : 0.0;
    previousSample = input.sample;
    const double hold = settings.holdSeconds;
    const float threshold = settings.admissionDb();
    const float motion = float(-std::expm1(-dt/settings.motionSeconds));
    const float level = float(-std::expm1(-dt/.16));
    std::erase_if(tracks,[&](const Track& t) {
        return now-t.lastSeen >= (t.displayId ? hold : .09);
    });

    // Match surviving DSP IDs first. A returning sound with a new DSP ID
    // may reclaim a held bar only when its pan and register both agree.
    auto observe = [&](Track& t, const Object& o) {
        t.shape = smooth(t.shape,o,motion);
        t.salience = std::lerp(t.salience,o.relativeDb,level);
        t.lastSeen = now;
        t.sourceId = o.id;
    };
    std::vector<const Object*> newSources;
    for (const auto& o : input.objects) {
        if (o.releasing || o.levelDb < -78) continue;
        auto found = std::find_if(tracks.begin(),tracks.end(),[&](auto& t){return t.sourceId==o.id;});
        if (found != tracks.end()) {
            if (o.relativeDb >= threshold-4) observe(*found,o);
        } else if (o.relativeDb >= threshold) {
            newSources.push_back(&o);
        }
    }
    std::stable_sort(newSources.begin(),newSources.end(),[](auto* a,auto* b){return a->relativeDb>b->relativeDb;});
    for (auto* o : newSources) {
        Track* match = nullptr;
        float best = 1;
        for (auto& t : tracks) {
            if (!t.displayId || t.lastSeen == now) continue;
            // The old DSP ID can still return during its own short release.
            if (std::any_of(input.objects.begin(),input.objects.end(),
                            [&](const Object& raw){return raw.id==t.sourceId;})) continue;
            float cost = std::abs(std::log2(o->centreHz/t.shape.centreHz))/.50f
                       + std::abs(o->pan-t.shape.pan)/.28f;
            if (cost < best) { match = &t; best = cost; }
        }
        if (match) observe(*match,*o);
        else tracks.push_back({*o,o->id,0,now,now,0,o->relativeDb});
    }

    std::vector<Track*> challengers;
    for (auto& t : tracks) {
        const double attack = t.salience > -6 ? .045 : .105;
        if (!t.displayId && t.lastSeen==now && now-t.firstSeen>=attack && t.salience>=threshold)
            challengers.push_back(&t);
    }
    std::stable_sort(challengers.begin(),challengers.end(),[](auto* a,auto* b){return a->salience>b->salience;});
    int occupied = int(std::count_if(tracks.begin(),tracks.end(),[](auto& t){return t.displayId!=0;}));
    for (auto* t : challengers) {
        if (occupied >= settings.objectLimit()) {
            // An incumbent gets a minimum reading time. Afterwards another
            // part must lead by 6 dB, with a gentler barrier as the incumbent fades.
            Track* weakest = nullptr;
            float score = t->salience-6.f;
            for (auto& incumbent : tracks) {
                if (!incumbent.displayId || now-incumbent.admitted < hold) continue;
                float sustained = incumbent.salience - float(12*(now-incumbent.lastSeen)/hold);
                if (sustained < score) { weakest = &incumbent; score = sustained; }
            }
            if (!weakest) break;
            weakest->displayId = 0;
            weakest->firstSeen = now;
        } else {
            ++occupied;
        }
        t->displayId = t->sourceId;
        t->admitted = now;
    }

    Frame result{input.sample,{}};
    for (const auto& t : tracks) {
        if (!t.displayId) continue;
        auto o = t.shape;
        o.id = t.displayId;
        o.releasing = t.lastSeen < now;
        float u = float(std::clamp((now-t.lastSeen)/hold,0.0,1.0));
        o.presence = 1-u*u*(3-2*u);
        result.objects.push_back(o);
    }
    return result;
}
}
