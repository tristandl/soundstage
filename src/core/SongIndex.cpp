#include "SongIndex.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace stage {
BandPowers spectralShape(const Object& o) {
    BandPowers shape{};
    const float power=std::accumulate(o.spectrum.begin(),o.spectrum.end(),0.f);
    if (power>1e-12f) for (size_t i=0;i<shape.size();++i) shape[i]=std::sqrt(o.spectrum[i]/power);
    return shape;
}
float shapeSimilarity(const BandPowers& a,const BandPowers& b) {
    return std::inner_product(a.begin(),a.end(),b.begin(),0.f);
}
namespace {
constexpr int block=192, registers=21, positions=7;
int regionFor(const Object& o) {
    int bin=std::clamp(int(std::round(2*std::log2(o.centreHz/20.f))),0,registers-1);
    int pan=std::clamp(int(std::round(3*(o.pan+1))),0,positions-1);
    return bin*positions+pan;
}
// Test whether treble accents recur at a plausible subdivision across several
// cycles. Normalise within each region so a quiet part can compete on rhythm.
float pulseStrength(const std::array<float,block>& power,int length,double dt) {
    if (length*dt<.65) return 0;
    std::array<float,block> onset{};
    float peak=*std::max_element(power.begin(),power.begin()+length);
    if (peak<=0) return 0;
    for (int i=1;i<length;++i)
        onset[i]=std::max(0.f,std::sqrt(power[i]/peak)-std::sqrt(power[i-1]/peak));
    // A small timing tolerance accommodates subdivisions between two hops.
    auto raw=onset;
    for (int i=1;i+1<length;++i) onset[i]=.25f*raw[i-1]+.50f*raw[i]+.25f*raw[i+1];
    auto correlation=[&](int lag) {
        float a=0,b=0,aa=0,bb=0,ab=0;
        const int n=length-lag;
        for (int i=lag;i<length;++i) {
            const float x=onset[i],y=onset[i-lag];
            a+=x; b+=y; aa+=x*x; bb+=y*y; ab+=x*y;
        }
        const float vx=aa-a*a/n,vy=bb-b*b/n;
        if (std::min(vx,vy)<.0006f*n) return 0.f;
        return (ab-a*b/n)/std::sqrt(vx*vy);
    };
    float best=0;
    const int end=std::min(int(.26/dt),length/4);
    for (int lag=std::max(2,int(.075/dt));lag<=end;++lag)
        best=std::max(best,.55f*correlation(lag)+.45f*correlation(2*lag));
    return std::clamp((best-.16f)/.55f,0.f,1.f);
}
struct Summary {
    SongRegion region;
    int count{},windows{};
    float best=-1,pulseSquared{};
    void add(const Summary& w,float rhythm,float merit) {
        count+=w.count; ++windows;
        auto& r=region; const auto& local=w.region;
        for (size_t b=0;b<r.shape.size();++b) r.shape[b]+=local.shape[b];
        for (size_t k=0;k<r.cues.size();++k) r.cues[k]+=local.cues[k];
        r.pan+=local.pan; r.hz+=local.hz; r.voiced+=local.voiced; r.tonal+=local.tonal;
        r.sustain+=local.sustain; r.bandwidth+=local.bandwidth; r.movement+=local.movement;
        r.pulse+=rhythm; pulseSquared+=rhythm*rhythm;
        if (merit>best) { best=merit; r.passage=local.passage; r.sample=local.sample; }
    }
    void appendTo(SongIndex& index,double dt) const {
        if (best<0 || count*dt<.30) return;
        auto r=region; const float n=float(count);
        const float norm=std::sqrt(shapeSimilarity(r.shape,r.shape));
        if (norm<1e-6f) return;
        for (auto& b:r.shape) b/=norm;
        for (auto& cue:r.cues) cue=std::sqrt(cue/n);
        r.hz=std::exp2(r.hz/n); r.pan/=n; r.tonal/=n; r.voiced/=n; r.sustain/=n; r.bandwidth/=n; r.movement/=n;
        r.seconds=float(n*dt); r.pulse=.5f*(r.pulse/windows+std::sqrt(pulseSquared/windows));
        index.regions.push_back(std::move(r));
    }
};
struct Cell {
    Summary window,all,beats;
    std::array<float,block> envelope{};
    float previousPeak{};
    int heldHops{};
};

}
struct SongSurvey::Impl {
    explicit Impl(double step):dt(step) {}
    double dt;
    int offset=0;
    std::int64_t blockStart{},blockEnd{};
    std::array<Cell,registers*positions> cells{};
    void closeBlock() {
        for (auto& c:cells) {
            auto& w=c.window;
            if (!w.count) continue;
            if (w.count*dt>=.09) {
                const float rhythm=pulseStrength(c.envelope,offset,dt);
                c.all.add(w,rhythm,w.best+.22f*std::min(1.,w.count*dt/.65));
                if (w.region.passage.centreHz>2200 && w.count*dt>=.32 && rhythm>=.44f) {
                    c.beats.add(w,rhythm,.65f*rhythm+.35f*w.best);
                    c.beats.region.rhythmicPassages.push_back({blockStart,blockEnd});
                }
            }
            c.envelope.fill(0); w={};
        }
        offset=0;
    }
    void observe(const Frame& f) {
        if (!offset) blockStart=f.energySample;
        blockEnd=f.energySample+1;
        std::array<const Object*,registers*positions> strongest{};
        for (const auto& o:f.objects) {
            if (o.releasing || o.rmsDbfs < -76 || o.centreHz<20 || o.highHz<o.lowHz || o.lowHz<=0) continue;
            auto& incumbent=strongest[regionFor(o)];
            if (!incumbent || o.rmsDbfs>incumbent->rmsDbfs) incumbent=&o;
        }
        for (size_t i=0;i<strongest.size();++i) if (strongest[i]) {
            const auto& o=*strongest[i]; auto& c=cells[i]; auto& w=c.window; auto& r=w.region;
            ++w.count;
            const auto shape=spectralShape(o);
            for (size_t b=0;b<shape.size();++b) r.shape[b]+=shape[b];
            for (size_t k=0;k<r.cues.size();++k) r.cues[k]+=o.instrumentScores[k]*o.instrumentScores[k];
            c.envelope[offset]=std::pow(10.f,o.rmsDbfs*.1f);
            r.hz+=std::log2(o.centreHz); r.pan+=o.pan;
            r.bandwidth+=std::log2(o.highHz/o.lowHz);
            r.tonal+=std::clamp((o.peakShare-.08f)/.54f,0.f,1.f);
            float harmonics=o.fundamentalHz>0 ? 1.f : 0.f;
            if (harmonics==0 && o.peakHz>85 && o.peakHz<1600 && o.peakShare>.24f) {
                // Partial peaks can be measured as separate boxes. Require
                // agreement in both harmonic spacing and stereo placement.
                unsigned mask=0;
                for (const auto& other:f.objects) {
                    if (other.releasing || other.peakShare<.20f || std::abs(other.pan-o.pan)>.14f) continue;
                    const float ratio=other.peakHz/o.peakHz;
                    const int partial=int(std::round(ratio));
                    if (partial>=2 && partial<=8 && std::abs(ratio-partial)<.025f*partial)
                        mask|=1u<<partial;
                }
                if (mask && (mask&(mask-1))) harmonics=.70f;
            }
            r.voiced+=harmonics;
            const bool held=offset>0 && c.envelope[offset-1]>0 && c.previousPeak>0 &&
                            std::abs(std::log2(o.peakHz/c.previousPeak))<.095f;
            c.heldHops=held ? c.heldHops+1 : 1; c.previousPeak=o.peakHz;
            r.sustain+=std::min(1.,c.heldHops*dt/.16);
            if (offset>0 && c.envelope[offset-1]>0)
                r.movement+=std::min(1.f,std::abs(10.f*std::log10(c.envelope[offset]/c.envelope[offset-1]))/7.f);
            const float norm=std::sqrt(shapeSimilarity(r.shape,r.shape));
            const float typical=shapeSimilarity(r.shape,shape)/std::max(norm,1e-6f);
            const float merit=.50f*typical+.35f*std::clamp((o.rmsDbfs+70)/50,0.f,1.f)+.25f*o.confidence
                             +.10f*std::clamp((o.registerDb+24)/24,0.f,1.f);
            if (merit>w.best) { w.best=merit; r.passage=o; r.sample=f.energySample; }
        }
        if (++offset==block) closeBlock();
    }
    SongIndex finish() {
        if (offset) closeBlock();
        SongIndex index;
        for (const auto& c:cells) {
            c.all.appendTo(index,dt); c.beats.appendTo(index,dt);
        }
        return index;
    }
};
SongSurvey::SongSurvey(double dt):impl(std::make_unique<Impl>(dt)) {}
SongSurvey::~SongSurvey()=default;
void SongSurvey::observe(const Frame& f) {impl->observe(f);}
SongIndex SongSurvey::finish() {return impl->finish();}
}
