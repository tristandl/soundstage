#include "SongSuggestions.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace {
enum class Sound {unknown,kick,snare,shaker,bass,drum,organ,voice,bell,hat,guitar,piano};
struct Description { Sound sound{}; int pitch{},side{}; };
Description describe(juce::String name) {
    auto words=juce::StringArray::fromTokens(name.toLowerCase()," -_/(),.0123456789",{});
    auto has=[&](std::initializer_list<const char*> terms){
        for (const auto* term:terms) if (words.contains(term)) return true;
        return false;
    };
    Description d;
    if (has({"kick","kickdrum","bd"}) || (has({"bass"}) && has({"drum"}))) d.sound=Sound::kick;
    else if (has({"snare","sd","clap","claps"})) d.sound=Sound::snare;
    else if (has({"shaker","shakers","maraca","maracas","shekere","cabasa","rattle","tambourine"})) d.sound=Sound::shaker;
    else if (has({"bongo","bongos","sabar","conga","congas","djembe","toms","tom","drums","drum","percussion"})) d.sound=Sound::drum;
    else if (has({"hihat","hat","hats","cymbal","cymbals","ride","crash"})) d.sound=Sound::hat;
    else if (has({"bell","cowbell","agogo","agogô","triangle"})) d.sound=Sound::bell;
    else if (has({"bass","sub","bassline"})) d.sound=Sound::bass;
    else if (has({"vocal","vocals","vox","voice","singer","singing","choir","harmonies"})) d.sound=Sound::voice;
    else if (has({"guitar","guitars"})) d.sound=Sound::guitar;
    else if (has({"piano","rhodes","clavinet"})) d.sound=Sound::piano;
    else if (has({"organ","hammond","keys","keyboard","pad","synth"})) d.sound=Sound::organ;
    d.pitch=int(has({"high","higher"}))-int(has({"low","lower"}));
    d.side=int(has({"right"}))-int(has({"left"}));
    return d;
}
float unit(float x) { return std::clamp(x,0.f,1.f); }
float bandFit(float hz,float centre,float octaves) {
    return unit(1.f-std::abs(std::log2(hz/centre))/octaves);
}
float evidence(Sound kind,const stage::SongRegion& r) {
    const auto& q=r.cues;
    const float high=unit(std::log2(r.hz/2100.f));
    const float bass=unit(std::log2(285.f/r.hz));
    const float spread=unit(r.bandwidth/.85f);
    const float impulse=unit(r.movement*2.8f);
    const float harmonic=std::max(r.tonal,unit(r.voiced*2.5f));
    switch(kind) {
        case Sound::kick: return bass*(.72f*q[0]+.28f*impulse)*(.4f+.6f*bandFit(r.hz,75,1.8f));
        case Sound::snare: return .73f*q[1]+.27f*bandFit(r.hz,1500,2.f)*impulse*(1-.6f*harmonic);
        case Sound::shaker:
            return high*(1-.55f*r.tonal)*(.30f*spread+.50f*r.pulse+.20f*q[2]);
        case Sound::bass: return bass*(.50f*q[3]+.50f*harmonic*r.sustain*(1-.45f*impulse))*(.5f+.5f*bandFit(r.hz,96,2.2f));
        case Sound::drum: return .73f*q[4]+.27f*bandFit(r.hz,420,2.4f)*impulse;
        case Sound::organ: return bandFit(r.hz,550,3.f)*(.34f*q[5]+.42f*unit(4*r.voiced)+.24f*harmonic)*r.sustain*(1-.3f*impulse);
        case Sound::voice: return bandFit(r.hz,820,2.5f)*(.42f*unit(3*r.voiced)+.34f*spread+.24f*harmonic);
        case Sound::guitar: return bandFit(r.hz,480,2.5f)*(.45f*unit(3*r.voiced)+.30f*harmonic+.25f*impulse);
        case Sound::piano: return bandFit(r.hz,650,3.f)*(.45f*unit(3*r.voiced)+.25f*spread+.30f*impulse);
        case Sound::bell: return bandFit(r.hz,1900,2.3f)*r.tonal*(.6f+.4f*impulse);
        case Sound::hat: return high*(1-.65f*r.tonal)*(.38f*spread+.34f*impulse+.28f*r.pulse);
        default: return 0;
    }
}
float namedFit(const SongSuggestions::Prompt& prompt,const Description& d,const stage::SongRegion& r) {
    if (!r.rhythmicPassages.empty() && (prompt.example || (d.sound!=Sound::shaker && d.sound!=Sound::hat))) return 0;
    if (prompt.example) {
        float similarity=stage::shapeSimilarity(*prompt.example,r.shape)-.20f*std::abs(prompt.examplePan-r.pan);
        return unit((similarity-.68f)/.32f);
    }
    float score=evidence(d.sound,r);
    const float pivot=d.sound==Sound::drum ? 430.f : d.sound==Sound::bass ? 100.f : 900.f;
    if (d.pitch) score*=unit(.72f+.45f*d.pitch*std::log2(r.hz/pivot));
    if (d.side) score*=unit(.58f+1.65f*d.side*r.pan);
    return score;
}
}
void SongSuggestions::resolve(const stage::SongIndex& index,const std::vector<Prompt>& prompts) {
    results.assign(prompts.size(),{}); associations.clear();
    std::vector<Description> descriptions;
    for (const auto& p:prompts) descriptions.push_back(describe(p.name));
    for (size_t i=0;i<prompts.size();++i)
        results[i].status=descriptions[i].sound==Sound::unknown && !prompts[i].example
            ? "Unrecognised name" : "No clear match";
    for (size_t j=0;j<index.regions.size();++j) {
        const auto& r=index.regions[j];
        float first=0,second=0; int winner=-1;
        for (size_t i=0;i<prompts.size();++i) {
            const float fit=namedFit(prompts[i],descriptions[i],r);
            if (fit>first) { second=first; first=fit; winner=int(i); }
            else second=std::max(second,fit);
        }
        // Recurrence alone cannot distinguish two names for the same acoustic family.
        if (winner<0 || first<.49f || first-second<.065f) continue;
        const float support=unit(std::log1p(r.seconds)/std::log(9.f));
        const float score=first*(.85f+.15f*support);
        if (score<.47f) continue;
        auto& best=results[size_t(winner)];
        if (score>best.score) best={int(j),score,"Possible match"};
        associations.push_back({winner,int(j),score});
    }
    std::erase_if(associations,[&](const auto& a){return a.score+.16f<results[size_t(a.part)].score;});
    for (auto& f:results) if (f.region>=0) f={-1,0,"No clear passage"};
    for (const auto& a:associations) {
        auto& f=results[size_t(a.part)]; const auto& r=index.regions[size_t(a.region)];
        if (a.score>f.score && match(r.passage,index,r.sample).index==a.part)
            f={a.region,a.score,"Possible match"};
    }
}
SongSuggestions::Match SongSuggestions::match(const stage::Object& o,const stage::SongIndex& index,std::int64_t sample) const {
    const auto shape=stage::spectralShape(o);
    Match best,runner;
    for (const auto& a:associations) {
        const auto& r=index.regions[size_t(a.region)];
        const float octaves=std::abs(std::log2(std::max(20.f,o.centreHz)/r.hz));
        if (octaves>.92f || std::abs(r.pan-o.pan)>.48f) continue;
        if (sample>=0 && !r.rhythmicPassages.empty()) {
            const auto it=std::lower_bound(r.rhythmicPassages.begin(),r.rhythmicPassages.end(),sample,
                [](const auto& range,auto t){return range.end<=t;});
            if (it==r.rhythmicPassages.end() || sample<it->begin) continue;
        }
        const float fit=stage::shapeSimilarity(shape,r.shape)-.24f*std::abs(r.pan-o.pan)-.12f*octaves;
        if (fit<.72f) continue;
        const float score=.74f*fit+.26f*a.score;
        if (score>best.score) {
            if (a.part!=best.index) runner=best;
            best={a.part,score};
        } else if (a.part!=best.index && score>runner.score) runner={a.part,score};
    }
    return best.score>=.70f && best.score-runner.score>.035f ? best : Match{};
}
