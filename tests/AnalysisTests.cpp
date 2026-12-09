#include "Analysis.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr int rate=48000;
void check(bool ok,const std::string& message) { if (!ok) throw std::runtime_error(message); }
float tone(int sample,float hz) {return std::sin(2.0*std::numbers::pi*hz*sample/rate);}
template<class Fn> std::vector<stage::Frame> run(int hops,stage::Config cfg,Fn signal) {
    stage::Analyser engine(rate,cfg);
    std::vector<float> l(engine.hop()),r(l.size());
    std::vector<stage::Frame> out;
    for (int i=0; i<hops; ++i) {
        for (int j=0; j<engine.hop(); ++j) {
            auto pair=signal(i*engine.hop()+j); l[j]=pair.first; r[j]=pair.second;
        }
        auto f=engine.push(l.data(),r.data());
        if (f) out.push_back(std::move(*f));
    }
    return out;
}
stage::Object strongest(const stage::Frame& f) {
    check(!f.objects.empty(),"Expected a measured object");
    return *std::max_element(f.objects.begin(),f.objects.end(),[](auto& a,auto& b){return a.levelDb<b.levelDb;});
}
void spatial() {
    stage::Config c; c.lookaheadMs=0;
    for (auto gains : {std::pair{1.f,1.f},{1.f,0.f},{0.f,1.f},{1.f,.5f}}) {
        auto frames=run(60,c,[&](int n){float s=.5f*tone(n,750);return std::pair{s*gains.first,s*gains.second};});
        float target=(gains.second-gains.first)/(gains.first+gains.second);
        int id=strongest(frames[10]).id;
        for (size_t i=11; i<frames.size(); ++i) {
            auto o=strongest(frames[i]);
            check(std::abs(o.pan-target)<.02f,"Incorrect stereo placement");
            check(std::abs(o.left-target)<.025f && std::abs(o.right-target)<.025f,"Mono extent too wide");
            check(std::abs(o.centreHz-750)<8 && o.lowHz<=750 && o.highHz>=750 && o.highHz-o.lowHz<90,"Tonal spectral interval");
            check(id==o.id,"Steady source changed identity");
            check(stage::depth(o,{})<.07f,"Dry source moved into distance");
        }
    }
    std::mt19937 rng(0x513);
    std::uniform_real_distribution<float> noise(-.2f,.2f);
    auto wide=run(75,c,[&](int){return std::pair{noise(rng),noise(rng)};});
    float width=0,power=0; int broad=0;
    for (auto& o : wide.back().objects) {
        width+=(o.right-o.left)*(o.directPower+o.reflectedPower);
        power+=o.directPower+o.reflectedPower;
        if (o.highHz/o.lowHz>1.1f) ++broad;
        check(o.left>=-1 && o.right<=1 && o.left<=o.right,"Invalid bounds");
    }
    check(width/power>.6f && broad>0,"Diffuse source lost stereo extent or bandwidth");
}
void groupingAndLifetime() {
    stage::Config c; c.lookaheadMs=0;
    auto frames=run(120,c,[](int n){
        if (n>rate) return std::pair{0.f,0.f};
        return std::pair{.5f*tone(n,375),.12f*tone(n,3000)};
    });
    auto& f=frames[30]; check(f.objects.size()==2,"Separated tones were not grouped into two objects");
    auto a=f.objects[0], b=f.objects[1];
    if (a.pan>b.pan) std::swap(a,b);
    check(a.pan<-.98f && b.pan>.98f && b.centreHz>7*a.centreHz,"Frequency and pan assignment");
    check(a.levelDb-b.levelDb>10 && stage::opacity(a,.15f,42,1)>stage::opacity(b,.15f,42,1),"Independent loudness mapping");
    check(frames.back().objects.empty(),"Silence did not release identities");
    check(std::any_of(frames.begin(),frames.end(),[](auto& frame){
        return std::any_of(frame.objects.begin(),frame.objects.end(),[](auto o){return o.releasing && o.presence<1;});
    }),"Missing release phase");
}
void timing() {
    auto signal=[](int n){float s=tone(n,750)*(n<rate/3?.5f:.07f);return std::pair{s,s};};
    stage::Config instant; instant.lookaheadMs=0;
    auto base=run(100,instant,signal);
    for (int budget : {0,100,200,500,1000}) {
        stage::Config c; c.lookaheadMs=budget;
        stage::Analyser engine(rate,c);
        int futureHops=int((rate*budget/1000)/engine.hop());
        auto result=run(100,c,signal);
        check(result.size()==size_t(100-futureHops),"Unexpected latency or frame count");
        for (size_t i=0; i<result.size(); ++i) {
            check(result[i].sample==std::int64_t(i+1)*engine.hop(),"Shifted frame timestamp");
            auto a=strongest(base[i]),b=strongest(result[i]);
            check(a.id==b.id && a.pan==b.pan && a.levelDb==b.levelDb,"Lookahead moved or relabelled an audible event");
        }
        if (budget>=200) {
            auto a=strongest(base[19]), b=strongest(result[19]);
            check(b.reflectedPower>a.reflectedPower,"Lookahead did not use subsequent acoustic evidence");
        }
    }
    auto silence=run(25,instant,[](int){return std::pair{0.f,0.f};});
    for (const auto& f : silence) check(f.objects.empty(),"Silence emitted an object");
    auto second=run(100,instant,signal);
    check(strongest(second.back()).levelDb==strongest(base.back()).levelDb,"Non-deterministic result");
}
void mapping() {
    stage::Object o; o.directPower=.8f; o.reflectedPower=.2f; o.lowLoss=.3f; o.highLoss=.6f;
    o.relativeDb=-18; o.delayedEvidence=.4f;
    stage::DepthWeights w{0,0,0,0,0};
    check(stage::depth(o,w)==0,"Zeroed depth cues");
    w.lowLoss=1; check(std::abs(stage::depth(o,w)-.3f)<1e-6f,"LF weight");
    w={0,0,0,0,1}; check(std::abs(stage::depth(o,w)-.6f)<1e-6f,"HF weight");
    w={1,0,0,0,0}; check(std::abs(stage::depth(o,w)-.2f)<1e-6f,"Reflection energy ratio");
    check(stage::opacity(o,.2f,36,1)>.59f && stage::opacity(o,.2f,36,1)<.61f,"Opacity curve");
}
}
int main() {
    try {
        spatial(); groupingAndLifetime(); timing(); mapping();
        std::cout<<"Passed stereo, spectral, level, tracking, silence, timing, lookahead and mapping checks.\n";
    } catch (const std::exception& ex) {std::cerr<<ex.what()<<"\n"; return 1;}
}
