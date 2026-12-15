#include "Analysis.h"
#include "DisplayScene.h"
#include "PlaybackTiming.h"
#include "SpectralGeometry.h"
#include "SpectralSolo.h"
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
        float target=4.f/std::numbers::pi_v<float>*std::atan2(gains.second,gains.first)-1;
        const float expectedRms=10*std::log10(.0625f*(gains.first*gains.first+gains.second*gains.second));
        check(std::abs(strongest(frames[10]).rmsDbfs-expectedRms)<.05f,"Incorrect stereo mean-square calibration");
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
void spectralInterval() {
    // Equally energetic, bin-centred tones spanning a continuous register.
    auto broad=[](int sample) {
        float x=0;
        for (int bin=32;bin<=160;bin+=2) {
            const double phase=.31*bin*bin;
            x+=.012f*std::sin(2*std::numbers::pi*bin*sample/2048+phase);
        }
        return std::pair{x,x};
    };
    stage::Config cfg;
    auto wide=strongest(run(30,cfg,broad).back());
    check(std::abs(wide.lowHz-1050)<130 && std::abs(wide.highHz-3450)<130,
          "Broadband source did not span its middle 80% of energy");
    cfg.coverage=.5f;
    const auto narrow=strongest(run(30,cfg,broad).back());
    check(narrow.lowHz>wide.lowHz && narrow.highHz<wide.highHz,"Adjusting coverage should change both edges");
    auto bounds=stage::spectralBounds(15,157,94,false,1,5,58);
    check(bounds.top==15 && bounds.bottom==157,"Measured edges were clamped");
    bounds=stage::spectralBounds(14,18,112,false,1,5,58);
    check(bounds.top==14 && bounds.bottom==18,"Slow centre moved the measured interval");
    bounds=stage::spectralBounds(80,80,81,false,1,5,58);
    check(bounds.bottom-bounds.top==1,"Single-bin tones need a visible stroke");
    bounds=stage::spectralBounds(15,157,94,true,1,5,58);
    check(std::abs(bounds.bottom-bounds.top-58)<.001f,"Custom height limits");
}
void harmonicsAndOverlap() {
    // A voiced series and an independent right-hand tone occupy the same
    // quarter octave. The quiet tenth harmonic lies above the 80% interval.
    constexpr float base=187.5f;
    auto frames=run(90,{},[](int n) {
        float voice=0;
        constexpr std::array harmonics{.18f,.12f,.085f,.07f,.045f,0.f,0.f,0.f,0.f,.014f};
        for (size_t i=0;i<harmonics.size();++i) voice+=harmonics[i]*tone(n,(i+1)*base);
        float other=.085f*tone(n,1968.75f);
        return std::pair{.924f*voice+.383f*other,.383f*voice+.924f*other};
    });
    auto& frame=frames.back();
    auto voice=strongest(frame);
    check(std::abs(voice.fundamentalHz-base)<3 && std::abs(voice.pan+.5f)<.03f,
          "Same-pan harmonics did not follow their fundamental");
    check(voice.highHz>2.8f*base && voice.highHz<9*base,"Incorrect core interval for a voiced series");
    const int shared=int(std::round(4*std::log2(1875.f/20)));
    const float peak=*std::max_element(voice.spectrum.begin(),voice.spectrum.end());
    check(stage::bandVisible(voice.spectrum[shared],peak),"Missing quiet harmonic outside the 80% core");
    check(!stage::bandVisible(voice.spectrum[shared-2],peak),"Empty space between harmonics was filled");
    float total=0; int contributors=0;
    for (const auto& o : frame.objects) if (!o.releasing) {
        float sum=0; for (float power:o.spectrum) sum+=power;
        check(std::abs(10*std::log10(sum)-o.rmsDbfs)<.02f,"Per-part spectrum lost assigned energy");
        total+=sum;
        if (stage::bandVisible(o.spectrum[shared],*std::max_element(o.spectrum.begin(),o.spectrum.end())))
            ++contributors;
    }
    check(contributors==2,"An overlapping part was lost or counted twice");
    check(total>.015f && total<.022f,"Harmonic grouping lost or duplicated mix power");
    const int organ=int(stage::Instrument::organ);
    check(stage::suggestedInstrument(voice.instrumentScores,stage::allInstruments)==organ,
          "Sustained harmonic keys fixture should be a candidate for organ");
    check(stage::suggestedInstrument(voice.instrumentScores,stage::allInstruments ^ (1<<organ))!=organ,
          "Excluded instrument was still suggested");
    stage::InstrumentScores ambiguous{.8f,.79f};
    check(stage::suggestedInstrument(ambiguous,stage::allInstruments)==-1,"Ambiguous evidence must stay unlabelled");
}
void directionalShakerCue() {
    // A quiet, rapidly repeating noise-like treble texture in one ear, with
    // a stronger sustained bass in both. Swapping channels must swap the cue.
    stage::Config c; c.lookaheadMs=0;
    for (bool swap : {false,true}) {
        auto frames=run(150,c,[&](int n) {
            float texture=0;
            for (int k=0;k<24;++k)
                texture+=.001f*std::sin(2*std::numbers::pi*(5200+153*k)*n/rate+.53*k*k);
            texture*=.12f+.88f*std::exp(-float(n%(rate/8))/(rate*.029f));
            const float bass=.20f*tone(n,93.75f);
            return std::pair{bass+(swap?.22f:1.f)*texture,bass+(swap?1.f:.22f)*texture};
        });
        int matches=0,bassMatches=0;
        for (const auto& frame:frames) if (frame.sample>rate)
            for (const auto& o:frame.objects) {
                if (o.releasing) continue;
                const int guess=stage::suggestedInstrument(o.instrumentScores,stage::allInstruments);
                if (guess==int(stage::Instrument::shaker) && o.trebleSide==(swap?1:-1)) ++matches;
                if (guess==int(stage::Instrument::bass) && std::abs(o.pan)<.05f) ++bassMatches;
            }
        check(matches>30 && bassMatches>30,"Shaker cue or steady bass lost in mirrored fixture");
    }
}
void panAndLevelGeometry() {
    for (float pan : {-1.f,-.5f,0.f,.5f,1.f}) {
        check(stage::displayPan(pan,1)==pan,"Neutral spread changed balance");
        float wide=stage::displayPan(pan,2);
        check(std::abs(stage::displayPan(wide,.5f)-pan)<1e-5f && wide==-stage::displayPan(-pan,2),
              "Energy field and object position used different pan scales");
    }
    check(stage::displayPan(0,4)==0 && stage::displayPan(1,4)==1 && stage::displayPan(.5f,2)>.65f,
          "Spread should emphasise moderate pan and preserve the endpoints");
    stage::DepthAxis axis{50,500};
    stage::Object o; o.belowLoudestDb=-20; o.rmsDbfs=-50;
    float relative=axis.width(stage::levelFraction(o,40));
    float fixed=axis.width(stage::levelFraction(o,40,-10));
    check(relative>fixed && relative<axis.maxWidth() &&
          axis.x(0)-axis.maxWidth()/2>=axis.left && axis.x(1)+axis.maxWidth()/2<=axis.right,
          "Level width must follow the reference and fit at either end of the depth scale");
}
void quietStereoDetail() {
    auto song=[](int n) {
        float middle=.32f*tone(n,94)+.20f*tone(n,188)+.12f*tone(n,375)+.08f*tone(n,750);
        const float pulse=.3f+.7f*std::exp(-float(n%(rate/6))/(rate*.035f));
        const float hat=pulse*(.007f*tone(n,6000)+.006f*tone(n,6797));
        const float right=.015f*tone(n,1875);
        return std::pair{middle+hat+.2f*right,middle+.24f*hat+right};
    };
    auto frames=run(160,{},song);
    stage::DisplayScene scene({100,1,.32f});
    int highLeft=0,midRight=0,seen=0;
    for (auto& f : frames) {
        f.sample=f.energySample;
        const auto shown=scene.advance(f,rate);
        if (f.sample<rate/2) continue;
        ++seen;
        check(shown.objects.size()<=10,"Stereo detail bypassed the object limit");
        highLeft+=std::any_of(shown.objects.begin(),shown.objects.end(),[](const auto& o){
            return !o.releasing && o.centreHz>4500 && o.pan<-.35f;
        });
        midRight+=std::any_of(shown.objects.begin(),shown.objects.end(),[](const auto& o){
            return !o.releasing && o.centreHz>1500 && o.centreHz<2500 && o.pan>.4f;
        });
        float left=0,right=0;
        for (int row=32;row<stage::frequencyBands;++row)
            for (int col=0;col<stage::panColumns;++col)
                (col<stage::panColumns/2 ? left : right)+=f.energy[row*stage::panColumns+col];
        check(left>4*right && left>1e-9f,"Stereo field lost left treble energy");
    }
    check(highLeft>seen*.9 && midRight>seen*.9,"Quieter lateral detail was crowded out");
    auto centred=run(60,{},[](int n){float x=.4f*tone(n,750);return std::pair{x,x};}).back();
    check(centred.objects.size()==1,"A single centred tone split into multiple objects");
    for (int r=0;r<stage::frequencyBands;++r) for (int c=0;c<stage::panColumns;++c)
        if (c!=stage::panColumns/2) check(centred.energy[r*stage::panColumns+c]<1e-10f,"Invented lateral energy");
}
void percussionHistory() {
    // A quiet shaker-like pulse occupies only a few hops and need never win a bar.
    // Place four high-frequency noise bursts on the left over a loud shared bass.
    std::mt19937 rng(108);
    std::uniform_real_distribution<float> noise(-1,1);
    float previous=0;
    auto frames=run(130,{},[&](int n) {
        float bass=.4f*tone(n,94),white=noise(rng);
        float hit=(n>=rate/2 && n<rate*3/2 && n%(rate/4)<rate/32) ? .018f*(white-previous) : 0;
        previous=white;
        return std::pair{bass+hit,bass};
    });
    int attacks=0; bool wasHit=false;
    for (auto& f : frames) {
        const auto& p=f.percussion;
        check(p.sample==f.sample-360,"Percussion history drifted off the audio hop");
        const bool hit=p.power[1][0]>1e-6f;
        if (hit && !wasHit) ++attacks;
        if (hit) {
            check(p.power[1][0]>50*p.power[1][1],"Directional percussion lost its channel");
            check(std::abs(4*p.power[1][2]/p.power[1][0]-1)<.08f,"Side audition lost the panned pulse");
        } else if (p.sample<rate/2) check(p.power[1][2]==0,"Centred bass leaked into the side history");
        wasHit=hit;
    }
    check(attacks==4,"A brief percussion pulse was lost in the busier mix");
    // Trade two tones at a constant RMS within the same listening band.
    // The narrow-band change should still leave a visible onset.
    auto change=run(100,{},[](int n) {
        const float x=.05f*tone(n,n<rate/2?6000:9000);
        return std::pair{x,x};
    });
    float strongestRise=0,steadyRise=0;
    for (const auto& f : change) {
        const auto& p=f.percussion;
        if (std::abs(p.fluxSample-rate/2)<rate*.045) strongestRise=std::max(strongestRise,p.flux[1][0]);
        if (p.fluxSample>rate*.7) steadyRise=std::max(steadyRise,p.flux[1][0]);
        check(p.flux[1][2]==0,"A shared treble accent appeared in the sides lane");
    }
    check(strongestRise>.15f && steadyRise<.02f,"Spectral accents failed on a constant-level change of register");
    stage::PercussionBank lowRate(8000);
    auto unavailable=lowRate.sample(1,1);
    check(unavailable[1][0]==0 && unavailable[2][1]==0,"A band above Nyquist gave a false reading");
}
void visualTiming() {
    for (int fileRate : {24000,48000}) for (int window : {1024,2048,4096}) {
        stage::Config cfg; cfg.fftSize=window;
        stage::Analyser analyser(fileRate,cfg);
        stage::DisplayScene scene;
        const int onset=int(.35*fileRate), end=int(.55*fileRate), hop=analyser.hop();
        std::vector<float> block(hop);
        std::int64_t first=-1;
        for (int start=0;start<fileRate;start+=hop) {
            for (int j=0;j<hop;++j) {
                const int t=start+j;
                block[j]=t>=onset && t<end ? .5f*std::sin(2*std::numbers::pi*750*t/fileRate) : 0.f;
            }
            if (auto f=analyser.push(block.data(),block.data())) {
                f->sample=f->energySample;
                if (!scene.advance(*f,fileRate).objects.empty() && first<0) first=f->sample;
            }
        }
        std::cout<<fileRate<<" Hz, "<<window<<" FFT: first bar at "<<1000.*first/fileRate<<" ms for a 350 ms onset\n";
        check(first>=onset && first-onset<hop,"A confirmed note missed its onset by more than a hop");
    }
    check(stage::validOutputTime(100,100.025) && !stage::validOutputTime(100,0)
          && !stage::validOutputTime(100,8),"Invalid audio timestamp accepted");
    check(std::abs(stage::audibleStreamSeconds(100.04,100.02,48000,0,4096)-.02)<1e-9,"Block interpolation");
    check(stage::audibleStreamSeconds(99,100,48000,1200,4800)==.025,"Resume before first output");
    check(stage::audibleStreamSeconds(103,100,48000,0,4800)==.1,"Pause or EOF overshoot");
    check(stage::pictureTime(1,250,4)==1.25 && stage::pictureTime(1,-250,4)==.75,"Signed picture advance");
    check(stage::pictureTime(0,-250,4)==0 && stage::pictureTime(4,250,4)==4,"Trim at transport limits");
}
void spectralSolo() {
    using Solo=stage::SpectralSolo;
    // Two simultaneous notes share the same quarter octave. Halfway through
    // they exchange positions. Only the selected side should survive.
    for (float pan : {-.6f,.6f}) {
        stage::SongRegion region;
        region.passage.pan=region.pan=pan;
        region.shape[28]=region.passage.spectrum[28]=1.f; // 2560 Hz
        Solo solo(rate,Solo::Target(region));
        const auto l=std::cos((1+pan)*std::numbers::pi_v<float>/4);
        const auto r=std::sin((1+pan)*std::numbers::pi_v<float>/4);
        constexpr int hop=Solo::hop,half=64*hop;
        std::array<float,hop> left{},right{},outL{},outR{};
        double error[2]{},power[2]{};
        for (int start=0;start<2*half+Solo::latency;start+=hop) {
            for (int i=0;i<hop;++i) {
                const auto t=start+i;
                const auto primary=tone(t,t<half ? 2484.375f : 2625.f);
                const auto other=tone(t,t<half ? 2625.f : 2484.375f);
                const auto outside=tone(t,750);
                left[i]=t<2*half ? .2f*(l*(primary+outside)+r*other) : 0;
                right[i]=t<2*half ? .2f*(r*(primary+outside)+l*other) : 0;
            }
            solo.process(left.data(),right.data(),outL.data(),outR.data());
            for (int i=0;i<hop;++i) {
                const auto t=start+i-Solo::latency;
                if (t<4*hop || std::abs(t-half)<4*hop || t>=2*half-4*hop) continue;
                const auto reference=.2f*tone(t,t<half ? 2484.375f : 2625.f);
                error[t/half]+=std::pow(outL[i]-l*reference,2)+std::pow(outR[i]-r*reference,2);
                power[t/half]+=reference*reference;
            }
        }
        for (int i=0;i<2;++i)
            check(error[i]<.01*power[i],"Solo leaked the other side, shifted the target, or ignored a pan swap");
    }
}
namespace temporal {
using Solo=stage::SpectralSolo;
constexpr int note=24576;
constexpr int length=note*6;
float pitch(int i) {return (i/note)%2==0 ? 70.3125f : 93.75f;}
float wave(int i) {
    const float root=pitch(i);
    const float env=.8f+.17f*tone(i,5.86f);
    const float bass=env*(.13f*tone(i,root)+.064f*tone(i,2*root)+.045f*tone(i,3*root)+.026f*tone(i,10*root));
    // The voice shares the centre and some of the bass's quarter octaves.
    const float voice=(.68f+.23f*tone(i,3.4f))*(.05f*tone(i,328.125f)+.042f*tone(i,656.25f)+.039f*tone(i,984.375f)+.03f*tone(i,1312.5f));
    // Every note gets a separate sub attack on the very same fundamental.
    const int sinceAttack=i%note-12288;
    const float kick=sinceAttack>=0 && sinceAttack<3072 ? .30f*tone(i,root) : 0;
    return bass+voice+kick;
}
stage::SongIndex analyse() {
    stage::Analyser analyser(rate,{});
    const int step=analyser.hop();
    stage::SongSurvey scan(double(step)/rate,rate,2048);
    std::vector<float> in(step);
    int stacks=0,attack=0;
    for (int i=0;i<length+rate/3;i+=step) {
        for (int k=0;k<step;++k) in[k]=i+k<length ? wave(i+k) : 0.f;
        auto f=analyser.push(in.data(),in.data());
        if (!f || f->energySample<0 || f->energySample>=length) continue;
        scan.observe(*f);
        for (auto& o:f->objects) if (!o.releasing && o.fundamentalHz>0 && o.fundamentalHz<135) {
            ++stacks;
            if (f->energySample%note>13000 && f->energySample%note<15000) ++attack;
        }
    }
    check(stacks>85 && attack>4,"Bass stacks disappeared below 82 Hz or during sub attacks");
    return scan.finish();
}
std::vector<float> render(const Solo::Target& t,int start=0,Solo::Output output=Solo::Output::stem) {
    Solo mask(rate,t,output);
    mask.startAt(double(start)/rate);
    std::array<float,Solo::hop> in{},a{},b{};
    std::vector<float> result(length);
    for (int i=start;i<length+Solo::latency;i+=Solo::hop) {
        for (int k=0;k<Solo::hop;++k) in[k]=i+k<length ? wave(i+k) : 0;
        mask.process(in.data(),in.data(),a.data(),b.data());
        const int offset=i-Solo::latency;
        if (offset>=start) std::copy_n(a.data(),Solo::hop,result.data()+offset);
    }
    return result;
}
float projection(const std::vector<float>& audio,float hz,int start,int count) {
    double sum=0;
    for (int i=start;i<start+count;++i) sum+=audio[i]*tone(i,hz);
    return float(2*sum/count);
}

void pairMotion() {
    for (bool same:{true,false}) {
        auto frames=run(70,{},[=](int n) {
            float envelope=.65f+.30f*tone(n,5.f);
            float upper=same ? envelope : 1.30f-envelope;
            float mix=.15f*envelope*tone(n,70.3125f)+.06f*upper*tone(n,210.9375f);
            return std::pair{mix,mix};
        });
        int grouped=0;
        for (const auto& f:frames) for (const auto& o:f.objects)
            if (!o.releasing && std::abs(o.fundamentalHz-70.3125f)<3.f) ++grouped;
        check(same ? grouped>26 : grouped<4,"A static frequency ratio overruled common or opposing motion");
    }
}
void deviceRate() {
    // A scan made at 48 kHz, played on a 44.1 kHz device after a seek.
    auto notes=std::make_shared<stage::NoteTimeline>();
    notes->binHz=48000./2048;
    notes->hopSeconds=.015;
    stage::SongRegion r;
    r.texture=stage::Texture::mellow;
    r.key=312;
    r.shape[12]=r.passage.spectrum[12]=1;
    r.notes=notes;
    for (int i=0;i<30;++i)
        notes->slices.push_back({4.0+i*.015,{{937.5f,0,1,r.key},{960.9375f,0,1,r.key},{914.0625f,0,1,r.key}}});
    auto measure=[&](double start) {
        Solo mask(44100,Solo::Target(r),Solo::Output::stem);
        mask.startAt(start);
        std::array<float,Solo::hop> in{},l{},right{};
        double sum=0;
        for (int h=0;h<20;++h) {
            for (int k=0;k<Solo::hop;++k)
                in[k]=float(.1*std::sin(2*std::numbers::pi*937.5*(h*Solo::hop+k)/44100));
            mask.process(in.data(),in.data(),l.data(),right.data());
            if (h>6) for (float v:l) sum+=v*v;
        }
        return sum;
    };
    check(measure(4)>10 && measure(0)<.01,"Notes were looked up at the device rate or wrong playhead position");
}
void separation() {
    const auto index=analyse();
    auto it=std::find_if(index.regions.begin(),index.regions.end(),[](auto& r){
        return r.texture==stage::Texture::bassNote && std::abs(r.pan)<.1f;
    });
    check(it!=index.regions.end() && it->notes,"No bass guidance in the full-song scan");
    Solo::Target follow(*it),fixed=follow;
    fixed.masks.front().notes.reset();
    const auto guided=render(follow),prior=render(fixed);
    struct Levels {float bass{},upper{},voice{},attack{};};
    auto measure=[](const auto& y) {
        Levels m;
        for (int i=0;i<length;i+=note) {
            const auto f=pitch(i);
            m.bass+=std::abs(projection(y,f,i+4096,6144));
            m.upper+=std::abs(projection(y,10*f,i+4096,6144));
            m.voice+=std::abs(projection(y,328.125f,i+4096,6144));
            m.attack+=std::abs(projection(y,f,i+12800,2048));
        }
        return m;
    };
    const auto a=measure(guided),b=measure(prior);
    check(a.bass>.48f && a.upper>.08f,"Lost the bass note or its tenth partial");
    check(a.voice<b.voice*.65f && a.attack<b.attack*.65f,
          "Shared timing did not reduce independent vocal and kick leakage");
    const auto muted=render(follow,0,Solo::Output::remainder);
    const auto seek=render(follow,note);
    for (int i=0;i<length;++i) {
        check(std::abs(guided[i]+muted[i]-wave(i))<2e-5f,"Guidance broke complementary mute");
        if (i>note+8192) check(std::abs(guided[i]-seek[i])<2e-5f,"Seek restarted note guidance at zero");
    }
    Solo::Target split;
    Solo::Bounds lo; lo.high=300;
    split.add(*it,lo);
    check(measure(render(split)).upper<.003f,"Guidance overrode an explicit frequency split");
}
}
void editedSolo() {
    using Solo=stage::SpectralSolo;
    stage::SongRegion region;
    region.shape[28]=region.passage.spectrum[28]=1;
    region.passage.left=-.6f;
    region.passage.right=.6f;
    // Two FFT-aligned notes with opposite pan in one broad scanned object.
    // The same pair is divided using frequency and stereo boundaries.
    for (const auto byPan:{false,true}) {
        Solo::Bounds low,high;
        if (byPan) low.right=high.left=0;
        else low.high=high.low=2550;
        for (int choice=0;choice<3;++choice) {
            Solo::Target target;
            if (choice!=1) target.add(region,low);
            if (choice!=0) target.add(region,high);
            Solo solo(rate,target);
            std::array<float,Solo::hop> l{},r{},outL{},outR{};
            double first=0,second=0;
            for (int j=0;j<28;++j) {
                for (int k=0;k<Solo::hop;++k) {
                    const int n=j*Solo::hop+k;
                    l[k]=.1f*tone(n,2437.5f)+.055f*tone(n,2625);
                    r[k]=.055f*tone(n,2437.5f)+.1f*tone(n,2625);
                }
                solo.process(l.data(),r.data(),outL.data(),outR.data());
                if (j<8) continue;
                for (int k=0;k<Solo::hop;++k) {
                    const int n=j*Solo::hop+k-Solo::latency;
                    first+=outL[k]*tone(n,2437.5f);
                    second+=outR[k]*tone(n,2625);
                }
            }
            check(choice==1 ? std::abs(first)<2 : first>30,"Edited mask failed on the lower left tone");
            check(choice==0 ? std::abs(second)<2 : second>30,"Edited mask failed on the upper right tone");
        }
    }
}
void mapping() {
    stage::Object o; o.directPower=.8f; o.reflectedPower=.2f; o.lowLoss=.3f; o.highLoss=.6f;
    o.relativeDb=-18; o.belowLoudestDb=-18; o.rmsDbfs=-28; o.delayedEvidence=.4f;
    stage::DepthWeights w{0,0,0,0,0};
    check(stage::depth(o,w)==0,"Zeroed depth cues");
    w.lowLoss=1; check(std::abs(stage::depth(o,w)-.3f)<1e-6f,"LF weight");
    w={0,0,0,0,1}; check(std::abs(stage::depth(o,w)-.6f)<1e-6f,"HF weight");
    w={1,0,0,0,0}; check(std::abs(stage::depth(o,w)-.2f)<1e-6f,"Reflection energy ratio");
    check(std::abs(stage::opacity(o,.2f,36,1,-10)-.6f)<.001f,"Fixed reference uses dBFS");
    o.rmsDbfs=-5;
    check(stage::opacity(o,.2f,36,1,-10)==1,"Loud sounds reach full opacity");
    check(stage::opacity(o,.2f,36,1)>.59f && stage::opacity(o,.2f,36,1)<.61f,"Opacity curve");
}
}
int main() {
    try {
        spectralSolo(); temporal::pairMotion(); temporal::deviceRate(); temporal::separation(); editedSolo(); spatial(); groupingAndLifetime(); spectralInterval(); harmonicsAndOverlap(); panAndLevelGeometry(); directionalShakerCue(); timing(); visualTiming(); percussionHistory(); quietStereoDetail(); mapping();
        std::cout<<"Passed stereo, spectral, level, tracking, silence, timing, lookahead and mapping checks.\n";
    } catch (const std::exception& ex) {std::cerr<<ex.what()<<"\n"; return 1;}
}
