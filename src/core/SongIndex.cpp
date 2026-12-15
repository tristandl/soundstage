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
Texture textureOf(const Object& o) {
    if (o.fundamentalHz>0) {
        if (o.fundamentalHz<135) return Texture::bassNote;
        return o.centreHz>2.6f*o.fundamentalHz ? Texture::bright : Texture::mellow;
    }
    // The bass cue decays slowly. A kick landing on a sustained bass note
    // can still have a high bass score inherited from the previous frame.
    const auto bass=o.instrumentScores[size_t(Instrument::bass)];
    const auto kick=o.instrumentScores[size_t(Instrument::kick)];
    if (o.peakHz>=40 && o.centreHz<160 && bass>.5f && bass>.85f*kick) return Texture::bassNote;
    return Texture::general;
}
namespace {
constexpr int block=192, registers=21, positions=7, cellsPerSide=registers+3;
constexpr int envelopeBins=12;
int regionFor(const Object& o) {
    int bin=std::clamp(int(std::round(2*std::log2(o.centreHz/20.f))),0,registers-1);
    // A pitched phrase can move through several notes at one pan position.
    const auto texture=textureOf(o);
    if (texture!=Texture::general) bin=registers+int(texture)-1;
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
    double power{};
    struct Example { Object box; std::int64_t sample; float merit; };
    std::vector<Example> examples;
    void add(const Summary& w,float rhythm,float merit, const std::array<float,block>& levels,int window) {
        power+=w.power;
        region.envelope.resize((window+1)*envelopeBins);
        for (int i=0;i<block;++i) {
            auto& peak=region.envelope[window*envelopeBins+i*envelopeBins/block];
            peak=std::max(peak,std::sqrt(levels[i]));
        }
        count+=w.count; ++windows;
        auto& r=region; const auto& local=w.region;
        for (size_t b=0;b<r.shape.size();++b) r.shape[b]+=local.shape[b];
        for (size_t k=0;k<r.cues.size();++k) r.cues[k]+=local.cues[k];
        r.pan+=local.pan; r.hz+=local.hz; r.voiced+=local.voiced; r.tonal+=local.tonal;
        r.sustain+=local.sustain; r.bandwidth+=local.bandwidth; r.movement+=local.movement;
        r.pulse+=rhythm; pulseSquared+=rhythm*rhythm;
        // A very loud outlier from one window need not resemble the rest of
        // the song. Keep a bounded shortlist until the final shape is known.
        examples.push_back({local.passage,local.sample,merit});
        if (examples.size()>12) {
            auto weakest=std::min_element(examples.begin(),examples.end(),[](const auto& a,const auto& b) {
                return a.merit<b.merit;
            });
            examples.erase(weakest);
        }
    }
    void appendTo(SongIndex& index,double dt) const {
        if (examples.empty() || count*dt<.30) return;
        auto r=region; const float n=float(count);
        const float norm=std::sqrt(shapeSimilarity(r.shape,r.shape));
        if (norm<1e-6f) return;
        r.meanDb=float(10*std::log10(power/n));
        r.consistency=norm/n;
        for (auto& b:r.shape) b/=norm;
        for (auto& cue:r.cues) cue=std::sqrt(cue/n);
        r.hz=std::exp2(r.hz/n); r.pan/=n; r.tonal/=n; r.voiced/=n; r.sustain/=n; r.bandwidth/=n; r.movement/=n;
        r.seconds=float(n*dt); r.pulse=.5f*(r.pulse/windows+std::sqrt(pulseSquared/windows));
        float highest=-1;
        for (const auto& e:examples) {
            if (!r.phrases.empty() && std::none_of(r.phrases.begin(),r.phrases.end(),
                [&](const auto& span){return span.begin<=e.sample && e.sample<span.end;})) continue;
            const float typical=shapeSimilarity(spectralShape(e.box),r.shape)
                -.46f*std::abs(r.pan-e.box.pan)-.12f*std::abs(std::log2(e.box.centreHz/r.hz));
            const float quality=e.merit+.65f*typical;
            if (quality>highest) {highest=quality; r.passage=e.box; r.sample=e.sample;}
        }
        if (highest<0) return;
        r.texture=textureOf(r.passage);
        r.key=2*regionFor(r.passage)+int(!r.rhythmicPassages.empty());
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
    explicit Impl(double step,double sampleRate=0,int size=0):dt(step),rate(sampleRate),fftSize(size) {
        if (rate>0 && size>0) {
            notes=std::make_shared<NoteTimeline>();
            notes->hopSeconds=dt;
            notes->binHz=rate/size;
        }
    }
    double dt,rate;
    int fftSize;
    std::shared_ptr<NoteTimeline> notes;
    void capture(const Object& o,int key) {
        if (!o.bins || o.bins->empty()) return;
        const auto texture=textureOf(o);
        const bool pitched=texture!=Texture::general;
        // An unpitched bass drum is a competitor for the sub bins only.
        const bool attack=!pitched && o.centreHz<175 && o.instrumentScores[size_t(Instrument::kick)]>.25f;
        if (!pitched && !attack) return;
        float peak=0;
        for (const auto& b:*o.bins) peak=std::max(peak,b.power);
        for (const auto& b:*o.bins) {
            if (b.power<peak*.0005f || b.hz>5000 || std::abs(b.pan-o.pan)>.22f) continue;
            // A lone sustained note is useful evidence at its peak. It
            // cannot lay claim to every other bin in the same broad band.
            if (o.fundamentalHz<=0 && std::abs(b.hz-o.peakHz)>1.5*notes->binHz) continue;
            notes->slices.back().bins.push_back({b.hz,b.pan,std::sqrt(b.share),attack ? -1 : key});
        }
    }
    int offset=0,window=0;
    std::int64_t blockStart{},blockEnd{};
    std::array<std::int64_t,block> times{};
    std::array<Cell,cellsPerSide*positions> cells{};
    void closeBlock() {
        for (auto& c:cells) {
            auto& w=c.window;
            if (!w.count) continue;
            const auto texture=textureOf(w.region.passage);
            const bool pitched=texture==Texture::bright || texture==Texture::mellow;
            // A stray alignment of harmonics lasts only a hop or two in a busy
            // mix. Require repeated support in the same short phrase.
            if (pitched && w.count*dt>=.04) {
                const int radius=int(std::ceil(.075/dt));
                auto& phrases=c.all.region.phrases;
                for (int i=0;i<offset;++i) {
                    if (!c.envelope[i]) continue;
                    const int start=std::max(0,i-radius),end=std::min(offset,i+radius+1);
                    const int hits=int(std::count_if(c.envelope.begin()+start,c.envelope.begin()+end,
                        [](float v){return v>0;}));
                    if (hits*dt<.04) continue;
                    if (phrases.empty() || times[start]>phrases.back().end)
                        phrases.push_back({times[start],times[end-1]+1});
                    else phrases.back().end=times[end-1]+1;
                }
            }
            if (pitched ? (!c.all.region.phrases.empty() && c.all.region.phrases.back().end>blockStart) : w.count*dt>=.09) {
                const float rhythm=pulseStrength(c.envelope,offset,dt);
                c.all.add(w,rhythm,w.best+.22f*std::min(1.,w.count*dt/.65),c.envelope,window);
                if (w.region.passage.centreHz>2200 && w.count*dt>=.32 && rhythm>=.44f) {
                    c.beats.add(w,rhythm,.65f*rhythm+.35f*w.best,c.envelope,window);
                    c.beats.region.rhythmicPassages.push_back({blockStart,blockEnd});
                }
            }
            c.envelope.fill(0); w={};
        }
        ++window; offset=0;
    }
    void observe(const Frame& f) {
        if (notes) notes->slices.push_back({(f.sample-fftSize*.5)/rate,{}});
        if (!offset) blockStart=f.energySample;
        blockEnd=f.energySample+1;
        times[offset]=f.energySample;
        std::array<const Object*,cellsPerSide*positions> strongest{};
        for (const auto& o:f.objects) {
            if (o.releasing || o.rmsDbfs < -76 || o.centreHz<20 || o.highHz<o.lowHz || o.lowHz<=0) continue;
            auto& incumbent=strongest[regionFor(o)];
            if (!incumbent || ((o.fundamentalHz>0)!=(incumbent->fundamentalHz>0)
                    ? o.fundamentalHz>0 : o.rmsDbfs>incumbent->rmsDbfs)) incumbent=&o;
        }
        for (size_t i=0;i<strongest.size();++i) if (strongest[i]) {
            const auto& o=*strongest[i]; auto& c=cells[i]; auto& w=c.window; auto& r=w.region;
            if (notes) capture(o,2*int(i));
            ++w.count;
            const auto shape=spectralShape(o);
            for (size_t b=0;b<shape.size();++b) r.shape[b]+=shape[b];
            for (size_t k=0;k<r.cues.size();++k) r.cues[k]+=o.instrumentScores[k]*o.instrumentScores[k];
            c.envelope[offset]=std::pow(10.f,o.rmsDbfs*.1f);
            w.power+=c.envelope[offset];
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
            float merit=.50f*typical+.35f*std::clamp((o.rmsDbfs+70)/50,0.f,1.f)+.25f*o.confidence
                             +.10f*std::clamp((o.registerDb+24)/24,0.f,1.f);
            // Prefer examples that distinguish a sustained note from a drum
            // attack, even if the two occupy the very same frequency band.
            if (o.centreHz<160) {
                const auto contrast=o.instrumentScores[size_t(Instrument::bass)]-o.instrumentScores[size_t(Instrument::kick)];
                merit+=.35f*(textureOf(o)==Texture::bassNote ? contrast : -contrast);
            }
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
        for (auto& r:index.regions) r.notes=notes;
        return index;
    }
};
SongSurvey::SongSurvey(double dt):impl(std::make_unique<Impl>(dt)) {}
SongSurvey::SongSurvey(double dt,double rate,int fftSize):impl(std::make_unique<Impl>(dt,rate,fftSize)) {}
SongSurvey::~SongSurvey()=default;
void SongSurvey::observe(const Frame& f) {impl->observe(f);}
SongIndex SongSurvey::finish() {return impl->finish();}
}
