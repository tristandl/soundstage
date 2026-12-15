#include "SongSuggestions.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace {
enum class Sound {unknown,kick,snare,shaker,bass,drum,organ,voice,bell,hat,guitar,piano,horns};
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
    else if (has({"horn","horns","brass","trumpet","trumpets","trombone","sax","saxophone"})) d.sound=Sound::horns;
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
    // Use the resolved partials and their distribution for pitched families.
    // A loud drum in the same register should not turn a horn suggestion on.
    if (r.texture==stage::Texture::bassNote)
        return kind==Sound::bass ? .65f+.25f*q[3]+.1f*r.sustain : 0;
    if (r.texture==stage::Texture::bright) {
        if (kind==Sound::horns) return .50f+.24f*spread+.15f*bandFit(r.hz,1200,2.5f)+.11f*r.sustain;
        if (kind!=Sound::voice && kind!=Sound::guitar && kind!=Sound::piano) return 0;
    }
    if (r.texture==stage::Texture::mellow) {
        if (kind==Sound::organ) return .53f+.27f*r.sustain+.15f*bandFit(r.hz,460,2.5f);
        if (kind!=Sound::voice && kind!=Sound::guitar && kind!=Sound::piano) return 0;
    }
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
    float pivot=900.f;
    if (d.sound==Sound::drum) pivot=430.f;
    if (d.sound==Sound::bass) pivot=100.f;
    if (d.pitch) score*=unit(.72f+.45f*d.pitch*std::log2(r.hz/pivot));
    if (d.side) score*=unit(.58f+1.65f*d.side*r.pan);
    return score;
}

// Merge neighbouring masks and likely partials with coincident attacks.
// Well-separated left and right sounds can play exactly the same rhythm.
bool sameSource(const stage::SongRegion& a,const stage::SongRegion& b) {
    if (a.texture!=b.texture) return false;
    const float pan=std::abs(a.pan-b.pan);
    if (pan>.48f) return false;
    const float distance=std::abs(std::log2(a.hz/b.hz));
    if (distance<.78f && pan<.37f) return true;
    const float ratio=std::exp2(distance);
    const bool partial=ratio<8.1f && std::abs(ratio-std::round(ratio))<.08f*ratio;
    if (distance>1.15f && (!partial || pan>.19f)) return false;
    const auto count=std::min(a.envelope.size(),b.envelope.size());
    float sum=0,aa=0,bb=0;
    for (size_t i=1;i<count;++i) {
        const float x=std::max(0.f,a.envelope[i]-a.envelope[i-1]);
        const float y=std::max(0.f,b.envelope[i]-b.envelope[i-1]);
        sum+=x*y; aa+=x*x; bb+=y*y;
    }
    return sum>.62f*std::sqrt(aa*bb);
}

float discoveryScore(const stage::SongRegion& r,float loudest) {
    if (!r.rhythmicPassages.empty() || r.hz<35 || r.seconds<.6f) return 0;
    // High percussion is often buried in absolute level even when it is
    // prominent in the upper register.
    const float trebleLift=10.f*unit(std::log2(r.hz/1800.f));
    const float prominence=unit(1+(r.meanDb+trebleLift-loudest)/35.f);
    const float duration=unit(std::log1p(r.seconds)/std::log(25.f));
    const float definition=unit((r.consistency-.48f)/.46f);
    return .43f*prominence+.24f*duration+.23f*definition+.1f*r.passage.coherence;
}

float fitAt(const stage::Object& o,const stage::BandPowers& shape,const stage::SongRegion& r,
            std::int64_t sample) {
    const float pan=std::abs(o.pan-r.pan);
    const auto& spans=r.phrases.empty() ? r.rhythmicPassages : r.phrases;
    if (pan>.32f || o.rmsDbfs<r.meanDb-(r.phrases.empty() ? 9.f : 6.f)) return 0;
    if (sample>=0 && !spans.empty()) {
        const auto it=std::lower_bound(spans.begin(),spans.end(),sample,
            [](const auto& range,auto t){return range.end<=t;});
        if (it==spans.end() || sample<it->begin) return 0;
    }
    const float distance=std::abs(std::log2(std::max(20.f,o.centreHz)/r.hz));
    const float overlap=stage::shapeSimilarity(shape,r.shape);
    if (r.texture!=stage::Texture::general) {
        // A new note may have little overlap with the previous fundamental.
        return .81f+.19f*overlap-.48f*pan-.055f*distance;
    }
    if (distance>.82f) return 0;
    return overlap-.46f*pan-.12f*distance;
}
}
void SongSuggestions::resolve(const stage::SongIndex& index,const std::vector<Prompt>& prompts) {
    results.assign(prompts.size(),{}); matches.clear();
    std::vector<Description> descriptions;
    for (const auto& p:prompts) descriptions.push_back(describe(p.name));
    for (size_t i=0;i<prompts.size();++i)
        results[i].status=descriptions[i].sound==Sound::unknown && !prompts[i].example
            ? "Unrecognised name" : "No clear match";
    float loudest=-120;
    for (const auto& r:index.regions) loudest=std::max(loudest,r.meanDb);
    std::vector<Finding> other;
    for (size_t j=0;j<index.regions.size();++j) {
        const auto& r=index.regions[j];
        const auto shape=stage::spectralShape(r.passage);
        if (fitAt(r.passage,shape,r,r.sample)<.70f) continue;
        const float score=discoveryScore(r,loudest);
        if (score>=.62f) other.push_back({int(j),score,{}});
        float first=0,second=0; int winner=-1;
        for (size_t i=0;i<prompts.size();++i) {
            const float fit=namedFit(prompts[i],descriptions[i],r);
            if (fit>first) { second=first; first=fit; winner=int(i); }
            else second=std::max(second,fit);
        }
        if (winner<0 || first<.49f || first-second<.065f) continue;
        const float support=unit(std::log1p(r.seconds)/std::log(9.f));
        const float relative=unit(1+(r.meanDb-loudest)/32.f);
        const float merit=first*(.85f+.15f*support)*(.78f+.22f*relative);
        auto& best=results[size_t(winner)];
        if (merit>=.44f && merit>best.score) best={int(j),merit,"Possible match"};
    }
    for (size_t i=0;i<results.size();++i)
        if (results[i].region>=0) matches.push_back(int(i));

    // Keep useful sounds the vocabulary cannot explain. They retain their
    // own stereo/frequency descriptions until the listener assigns a name.
    std::stable_sort(other.begin(),other.end(),[](const auto& a,const auto& b){return a.score>b.score;});
    for (const auto& candidate:other) {
        const auto& region=index.regions[size_t(candidate.region)];
        const bool duplicate=std::any_of(matches.begin(),matches.end(),[&](int i){
            const auto& existing=index.regions[size_t(results[size_t(i)].region)];
            return sameSource(region,existing);
        });
        if (duplicate) continue;
        matches.push_back(int(results.size()));
        results.push_back(candidate);
    }
    // Two different names can point to very similar sounds. A result must
    // still be identifiable at its own passage once all competitors are known.
    std::vector<int> ambiguous;
    for (int i:matches) {
        const auto& f=results[size_t(i)];
        const auto& r=index.regions[size_t(f.region)];
        if (match(r.passage,index,r.sample).index!=i) ambiguous.push_back(i);
    }
    if (ambiguous.empty()) return;
    matches.clear();
    for (int i:ambiguous) results[size_t(i)]={-1,0,"No clear match"};
    results.erase(std::remove_if(results.begin()+prompts.size(),results.end(),
        [](const auto& f){return f.region<0;}),results.end());
    for (size_t i=0;i<results.size();++i)
        if (results[i].region>=0) matches.push_back(int(i));
}

void SongSuggestions::includeRegion(int region) {
    for (const auto& f:results) if (f.region==region) return;
    matches.push_back(int(results.size()));
    results.push_back({region,.5f,"Recovered from scan"});
}

SongSuggestions::Match SongSuggestions::match(const stage::Object& o,const stage::SongIndex& index,std::int64_t sample) const {
    const auto shape=stage::spectralShape(o);
    const auto texture=stage::textureOf(o);
    Match best,runner;
    for (const int i:matches) {
        const auto& f=results[size_t(i)];
        const auto& r=index.regions[size_t(f.region)];
        if (r.texture!=texture) continue;
        const float fit=fitAt(o,shape,r,sample);
        if (fit<.70f) continue;
        const float score=.85f*fit+.15f*f.score;
        if (score>best.score) {
            runner=best;
            best={i,score};
        } else if (score>runner.score) runner={i,score};
    }
    return best.score-runner.score>.025f ? best : Match{};
}
