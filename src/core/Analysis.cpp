#include "Analysis.h"
#include "PlaybackTiming.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <deque>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace stage {
namespace {
// Invert a sine/cosine constant-power panner using only its channel gains.
float stereoBalance(float left, float right) {
    return (4 / juce::MathConstants<float>::pi) * std::atan2(right,left) - 1;
}
float unit(float x) { return std::clamp(x, 0.0f, 1.0f); }
float db(float x) { return 10.0f * std::log10(std::max(x, 1.0e-12f)); }
constexpr int bands=frequencyBands, pans=panColumns, maxTracks=24;
int registerOf(float hz) { return hz<250 ? 0 : hz<1200 ? 1 : hz<3500 ? 2 : 3; }
struct Bin { float hz, power, pan, width, coherence, side, pcmPower, sustainedPan; int band; };
struct Seed { int band, pan; float energy; };
struct Weighted { float value, weight; };
float percentile(std::vector<Weighted>& data, float q) {
    std::sort(data.begin(), data.end(), [](auto a, auto b) { return a.value < b.value; });
    float total = 0;
    for (auto item : data) total += item.weight;
    float target = total * q;
    for (auto item : data) if ((target -= item.weight) <= 0) return item.value;
    return data.back().value;
}
struct Group {
    float fundamentalHz{};
    BandPowers spectrum{};
    Contributions contributions;
    std::vector<Weighted> freqs, left, right;
    float energy{}, pcmEnergy{}, logHz{}, pan{}, coherence{}, side{}, low{}, high{}, peak{}, peakHz{};
    void add(const Bin& b, float e) {
        energy += e;
        const float pcm=b.pcmPower * (e/b.power);
        pcmEnergy += pcm;
        spectrum[b.band] += pcm;
        contributions.push_back({b.hz,b.pan,pcm,unit(e/b.power)});
        logHz += e * std::log2(b.hz);
        pan += e * b.pan;
        coherence += e * b.coherence;
        side += e * b.side;
        low += b.hz < 250 ? e : 0;
        high += b.hz > 3500 ? e : 0;
        if (e > peak) { peak = e; peakHz = b.hz; }
        freqs.push_back({b.hz, e});
        left.push_back({std::max(-1.0f, b.pan - b.width), e});
        right.push_back({std::min(1.0f, b.pan + b.width), e});
    }
};
// Follow repeated rises in directional treble, independently of changing
// object IDs. Corroborate a pulse at its first and second repetition.
struct TrebleRhythm {
    std::array<float,128> history{};
    float previousDb=-100, strength{};
    int write{}, count{};
    void push(float power,float dt) {
        const float level=std::max(-90.f,db(power));
        history[write]=std::clamp((level-previousDb)/12.f,0.f,1.f);
        previousDb=level;
        write=(write+1)%int(history.size());
        count=std::min(count+1,int(history.size()));
        if (write%4) return;
        const int samples=std::min(count,int(std::round(1.25f/dt)));
        const int maxLag=std::min(samples/4,int(std::round(.24f/dt)));
        const int length=samples-2*maxLag;
        auto correlation=[&](int lag) {
            float sx=0,sy=0,xx=0,yy=0,xy=0;
            for (int i=0;i<length;++i) {
                int end=write+2*int(history.size())-1-i;
                const float x=history[size_t(end)%history.size()], y=history[size_t(end-lag)%history.size()];
                sx+=x; sy+=y; xx+=x*x; yy+=y*y; xy+=x*y;
            }
            const float vx=xx-sx*sx/length, vy=yy-sy*sy/length;
            if (std::min(vx,vy)<.0015f*length) return 0.f;
            return (xy-sx*sy/length)/std::sqrt(vx*vy);
        };
        float best=0;
        if (samples*dt>=.72f)
            for (int lag=std::max(2,int(std::ceil(.075f/dt)));lag<=maxLag;++lag)
                best=std::max(best,.58f*correlation(lag)+.42f*correlation(2*lag));
        strength=std::lerp(strength,unit((best-.18f)/.43f),.30f);
    }
};
struct Track {
    Object obj;
    float previousPower{}, peakPower{}, lowBase{}, highBase{};
    float transient{}, sustain{}, previousPeakHz{};
    int age{}, missed{}, troughHops{};
};

InstrumentScores instrumentEvidence(Track& t,const Object& o,float dt,float rhythm) {
    const float change=t.age ? std::abs(o.levelDb-db(t.previousPower)) : 0;
    const float step=unit((change-1.4f)/8);
    t.transient=std::max(step,t.transient*std::exp(-dt/.18f));
    // missed is incremented at the start of a hop, so one is uninterrupted.
    const float sustainTarget=(t.age && t.missed==1 && change<3) ? 1.f : 0.f;
    t.sustain=std::lerp(t.sustain,sustainTarget,1-std::exp(-dt/.15f));
    const float pitchFall=t.previousPeakHz>0 ? unit(std::log2(t.previousPeakHz/o.peakHz)*3) : 0;
    t.previousPeakHz=o.peakHz;
    const float percussive=std::max(t.transient,pitchFall);
    const float pitch=o.fundamentalHz>0 ? o.fundamentalHz : o.peakHz;
    const float low=unit(std::log2(230.f/pitch));
    const float tonal=o.fundamentalHz>0 ? 1.f : unit((o.peakShare-.12f)/.43f);
    const float noisy=unit((.32f-o.peakShare)/.26f);
    const float treble=unit(std::log2(o.centreHz/2700.f));
    const float mid=unit(std::log2(o.centreHz/120.f))*unit(std::log2(8000.f/o.centreHz));
    const float drumBody=unit(std::log2(o.peakHz/100.f))*unit(std::log2(2200.f/o.peakHz));
    return {low*o.lowFraction*(.20f+.80f*percussive),
            mid*noisy*(.22f+.78f*percussive),
            std::max(treble*noisy*(.35f+.45f*t.transient),
                     (o.trebleSide ? 1.f : 0.f)*unit(std::log2(o.centreHz/2000.f))*
                     unit(std::log2(o.highHz/o.lowHz)/.45f)*rhythm),
            low*tonal*t.sustain*(1-.55f*percussive),
            drumBody*tonal*(.12f+.88f*percussive),
            (o.fundamentalHz>0 ? 1.f : 0.f)*unit(std::log2(pitch/85.f))*t.sustain*(1-.60f*percussive)};
}
}

float depth(const Object& o, const DepthWeights& w) {
    const float reflected = o.reflectedPower / std::max(1.0e-12f, o.reflectedPower + o.directPower);
    const float distance = w.reflection * reflected + w.delay * o.delayedEvidence
        + w.level * unit(-o.relativeDb / 36.0f) + w.lowLoss * o.lowLoss + w.highLoss * o.highLoss;
    return unit(distance);
}
float levelFraction(const Object& o, float rangeDb, std::optional<float> reference) {
    const auto meter=o.displayMeter.value_or(MeterLevels{o.rmsDbfs,o.belowLoudestDb});
    const float level=reference ? meter.absoluteDb-*reference : meter.relativeDb;
    return unit(1 + level / std::max(1.0f, rangeDb));
}
float opacity(const Object& o, float floor, float rangeDb, float curve, std::optional<float> reference) {
    const float t=levelFraction(o,rangeDb,reference);
    return o.presence * (floor + (1 - floor) * std::pow(t, curve));
}

struct Analyser::Impl {
    Config cfg;
    PercussionBank percussion;
    // Measure rises in narrow treble bands so a quiet rhythmic change can
    // register underneath a steady, louder sound elsewhere in the same ear.
    using TrebleSpectrum=std::array<std::array<float,3>,18>;
    TrebleSpectrum previousMagnitude{},averageMagnitude{};
    LaneBands flux{};
    double rate;
    int n, step;
    std::int64_t time, energySample{};
    int nextId = 1;
    juce::dsp::FFT fft;
    std::vector<float> wl, wr, window;
    std::vector<std::complex<float>> inputL, inputR, specL, specR, cross;
    std::vector<float> autoL, autoR;
    std::vector<Track> tracks;
    std::deque<Frame> future;
    float referencePower{};
    std::array<float,4> registerPower{};
    std::array<std::array<float,4>,2> sideRegisterPower{};
    StereoEnergy stereoEnergy{};
    std::array<std::array<float,bands>,2> trebleMemory{};
    std::array<TrebleRhythm,2> trebleRhythm{};
    Impl(double r, Config c, std::int64_t start) :
        cfg(c), percussion(r), rate(r), n(c.fftSize), step(std::clamp(int(std::round(r * 0.015)), 1, n / 2)),
        time(start), fft(int(std::log2(n))), wl(n), wr(n), window(n), inputL(n), inputR(n),
        specL(n), specR(n), cross(n/2), autoL(n/2), autoR(n/2) {
        for (int i = 0; i < n; ++i)
            window[i] = 0.5f - 0.5f * std::cos(2.0f * juce::MathConstants<float>::pi * i / n);
    }
    std::vector<Bin> analyseBins(const float* l, const float* r) {
        std::move(wl.begin() + step, wl.end(), wl.begin());
        std::move(wr.begin() + step, wr.end(), wr.begin());
        std::copy_n(l, step, wl.end() - step);
        std::copy_n(r, step, wr.end() - step);
        double energySum=0, moment=0;
        for (int i = 0; i < n; ++i) {
            inputL[i] = wl[i] * window[i]; inputR[i] = wr[i] * window[i];
            double power=std::norm(inputL[i])+std::norm(inputR[i]);
            energySum+=power; moment+=i*power;
        }
        energySample = time-n + (energySum>1e-15 ? std::llround(moment/energySum) : n/2);
        fft.perform(inputL.data(), specL.data(), false);
        fft.perform(inputR.data(), specR.data(), false);
        std::vector<Bin> bins;
        bins.reserve(n / 2);
        TrebleSpectrum treble{};
        const float memory = std::exp(-step / float(rate * 0.10));
        for (int k = 1; k < n / 2; ++k) {
            float hz = float(k * rate / n);
            if (hz < 20 || hz > 20000) continue;
            auto lbin = specL[k], rbin = specR[k];
            float a = std::norm(lbin), b = std::norm(rbin);
            auto ab = lbin * std::conj(rbin);
            if (hz>=2000 && hz<16000) {
                auto& cell=treble[std::clamp(int(6*std::log2(hz/2000)),0,17)];
                const float scale=16.f/(3.f*n*n);
                cell[0]+=scale*a; cell[1]+=scale*b;
                cell[2]+=scale*.25f*std::norm(lbin-rbin);
            }
            autoL[k] = memory * autoL[k] + (1-memory) * a;
            autoR[k] = memory * autoR[k] + (1-memory) * b;
            cross[k] = memory * cross[k] + (1-memory) * ab;
            float energy = (a + b) * (8.0f / (3.0f * n * n));
            // Mild frequency weighting for grouping and relative level, not a LUFS meter.
            const float pcmPower=energy;
            energy *= 0.4f + 0.6f * std::min(1.0f, hz / 150.0f);
            if (energy < 1e-11f) continue;
            float pan = stereoBalance(std::sqrt(a),std::sqrt(b));
            float coh = unit(std::norm(cross[k]) / std::max(1e-20f, autoL[k]*autoR[k]));
            float side = unit(0.5f - ab.real() / (a + b));
            float extent = (1 - std::abs(pan)) * std::max(std::sqrt(1 - coh), std::max(0.0f, 2*side - 1));
            const float lMean=std::sqrt(autoL[k]),rMean=std::sqrt(autoR[k]);
            bins.push_back({hz,energy,pan,extent,coh,side,pcmPower,stereoBalance(lMean,rMean),int(std::round(bandFor(hz)))});
        }
        flux={};
        for (int i=0;i<int(treble.size());++i) {
            const float hz=2000*std::exp2((i+.5f)/6);
            for (int ch=0;ch<3;++ch) {
                const float mag=std::sqrt(treble[i][ch]);
                const float rise=std::clamp((mag-previousMagnitude[i][ch])/std::max(.00010f,averageMagnitude[i][ch]),0.f,2.f);
                previousMagnitude[i][ch]=mag;
                averageMagnitude[i][ch]=std::lerp(mag,averageMagnitude[i][ch],memory);
                for (size_t b=0;b<percussionBands.size();++b) {
                    const auto range=percussionBands[b];
                    if (hz>=range.low && hz<range.high) flux[b][ch]+=rise/(b==2 ? 6.f : 10.f);
                }
            }
        }
        return bins;
    }
    static float bandFor(float hz) { return std::clamp(4 * std::log2(hz / 20.0f), 0.0f, float(bands-1)); }
    static float panFor(float pan) { return (pan+1) * 0.5f * (pans-1); }

    // Broadband percussion may distribute little energy into each individual
    // mask. Collect connected treble bins that repeatedly favour the same ear.
    // Their complementary weights still go through the normal source masks.
    std::vector<float> trebleWeights(const std::vector<Bin>& bins) {
        std::vector<float> share(bins.size());
        std::array<std::array<float,bands>,2> current{};
        for (size_t i=0;i<bins.size();++i) {
            const auto& b=bins[i];
            if (b.hz<3500) continue;
            const int side=b.pan>0;
            const float support=std::max(b.coherence/.60f,(side?1:-1)*b.sustainedPan/.20f);
            share[i]=unit((std::abs(b.pan)-.12f)/.22f)*unit(support);
            current[side][int(bandFor(b.hz))]+=share[i]*b.power;
        }
        std::array<std::pair<int,int>,2> spans{};
        const float memory=std::exp(-step/float(rate*.16));
        for (int side=0;side<2;++side) {
            trebleRhythm[side].push(std::accumulate(current[side].begin(),current[side].end(),0.f),float(step/rate));
            auto& envelope=trebleMemory[side];
            for (int b=0;b<bands;++b) envelope[b]=std::lerp(current[side][b],envelope[b],memory);
            const float threshold=std::max(1e-10f,.035f * *std::max_element(envelope.begin(),envelope.end()));
            float best=0;
            for (int end=0;end<bands;) {
                if (envelope[end]<threshold) { ++end; continue; }
                int first=end; float sum=0;
                while (end<bands && envelope[end]>=threshold) sum+=envelope[end++];
                if (end-first>=3 && sum>best) { best=sum; spans[side]={first,end}; }
            }
        }
        for (size_t i=0;i<bins.size();++i) {
            const auto [first,end]=spans[bins[i].pan>0];
            const int band=int(bandFor(bins[i].hz));
            if (band<first || band>=end) share[i]=0;
        }
        return share;
    }

    // Follow resolved peaks for eight hops (about 120 ms at normal rates).
    // Compare changes in level and pitch, independent of the absolute levels
    // of the fundamental and its upper partials.
    struct Peak {
        size_t index;
        float hz,pan;
        int age=1;
        std::array<float,9> levels{},pitches{};
    };
    std::vector<Peak> lastPeaks;
    // Keep the narrow-bin envelopes too. A quiet partial near a louder
    // neighbour can stop being a local maximum while its level still
    // rises and falls with the lower note.
    std::array<std::vector<float>,9> envelopes;
    int cursor{};
    enum class Motion { unknown, linked, independent };
    Motion motion(const Peak& root,int k,float binHz) const {
        const int count=root.age;
        if (count<5) return Motion::unknown;
        float a=0,b=0,aa=0,bb=0,ab=0;
        for (int i=0;i<count;++i) {
            if (std::abs(root.pitches[i]-root.hz)>.22f*binHz) return Motion::unknown;
            const float x=root.levels[i]-root.levels[0];
            const float y=envelopes[(cursor+9-i)%9][k]-envelopes[cursor][k];
            if (std::abs(x)>18 || std::abs(y)>18) return Motion::unknown;
            a+=x; b+=y; aa+=x*x; bb+=y*y; ab+=x*y;
        }
        aa-=a*a/count; bb-=b*b/count; ab-=a*b/count;
        if (aa<.35f*count || bb<.35f*count) return Motion::unknown;
        const float correlation=ab/std::sqrt(aa*bb);
        if (correlation>.88f && aa+bb-2*ab<1.5f*count) return Motion::linked;
        if (correlation<.15f) return Motion::independent;
        return Motion::unknown;
    }
    void followPeak(Peak& p,float binHz) const {
        const float range=std::max(.65f*binHz,.065f*p.hz);
        auto it=std::lower_bound(lastPeaks.begin(),lastPeaks.end(),p.hz-range,
                                 [](const Peak& a,float hz){return a.hz<hz;});
        const Peak* best=nullptr;
        float cost=1.f;
        for (;it!=lastPeaks.end() && it->hz<p.hz+range;++it) {
            const float d=std::abs(p.hz-it->hz)/range+std::abs(p.pan-it->pan)/.25f;
            if (d<cost) {cost=d; best=&*it;}
        }
        p.pitches[0]=p.hz;
        if (!best) return;
        p.age=std::min(9,best->age+1);
        std::copy_n(best->levels.begin(),p.age-1,p.levels.begin()+1);
        std::copy_n(best->pitches.begin(),p.age-1,p.pitches.begin()+1);
    }
    struct Link {
        bool compatible{},moving{};
        float rootShare=1;
    };
    static Link comparePeaks(const Peak& base,const Peak& upper,int harmonic,float tolerance) {
        const int common=std::min(base.age,upper.age);
        // A fresh note on top of an already ringing one is weak evidence,
        // even if it lands on an exact harmonic for a few frames.
        if (common<5 && std::abs(base.age-upper.age)>3 && base.hz<135) return {};
        if (common<3) return {true,false};
        float mismatch=0,change=0,pitchError=0;
        std::array<float,9> ratios{};
        for (int i=0;i<common;++i) {
            ratios[i]=base.levels[i]-upper.levels[i];
            if (!i) continue;
            const float a=base.levels[i]-base.levels[i-1],b=upper.levels[i]-upper.levels[i-1];
            mismatch+=std::min(16.f,std::abs(a-b));
            change+=std::min(std::abs(a),std::abs(b));
            pitchError+=std::min(3.f,std::abs(base.pitches[i]*harmonic-upper.pitches[i])/tolerance);
        }
        std::sort(ratios.begin(),ratios.begin()+common);
        const float spread=ratios[common-1-common/6]-ratios[common/6];
        const float excess=base.levels[0]-upper.levels[0]-ratios[common/4];
        const float steps=float(common-1);
        const bool moving=change>3.f && mismatch<change*.55f && spread<3.5f;
        // Pitch bends, vibrato and changing formants move energy across
        // bins. Veto a resolved stack only on clear contradictory motion.
        const bool aligned=pitchError<steps*2.2f && spread<10.f && mismatch<steps*5.f;
        // A transient on the fundamental can add energy without brightening
        // the harmonics. Reserve the estimated excess for the residual masks.
        if (excess>4 && common>=5 && pitchError<steps*1.8f)
            return {true,false,std::pow(10.f,-.1f*excess)};
        if (harmonic>4 && base.hz<135 && common>=5 && mismatch>change && spread>2.5f)
            return {};
        return {aligned,moving};
    }

    // Only combine resolved partials. A spectral valley can separate two
    // harmonics of a voice just as easily as two independent instruments.
    std::vector<Group> harmonicGroups(const std::vector<Bin>& bins, const std::vector<float>& treble,
                                      std::vector<float>& assigned) {
        std::vector<Peak> peaks;
        const float binHz=float(rate/n);
        cursor=(cursor+1)%9;
        auto& envelope=envelopes[cursor];
        envelope.assign(size_t(n/2),-120.f);
        for (const auto& b:bins) if (b.hz<=5100) envelope[std::lround(b.hz/binHz)]=db(b.pcmPower);
        for (size_t i=0;i<bins.size();++i) {
            const auto& b=bins[i];
            if (b.hz>5000) break;
            if ((b.coherence<.80f && std::abs(b.pan)<.95f) || treble[i]>.25f || b.power<1e-9f) continue;
            const float left=i>0 && b.hz-bins[i-1].hz<1.5f*binHz ? bins[i-1].pcmPower : 0;
            const float right=i+1<bins.size() && bins[i+1].hz-b.hz<1.5f*binHz ? bins[i+1].pcmPower : 0;
            if (b.pcmPower<=std::max(left,right)) continue;
            const float a=db(left), c=db(right), middle=db(b.pcmPower);
            float offset=.5f*(a-c)/std::min(-1e-5f,a+c-2*middle);
            auto& p=peaks.emplace_back(Peak{i,b.hz+binHz*std::clamp(offset,-.5f,.5f),b.pan});
            p.levels[0]=middle;
            followPeak(p,binHz);
        }
        std::vector<Group> result;
        for (const auto& root : peaks) {
            if (root.hz>500 || result.size()>=6) break;
            if (root.hz<std::max(38.f,1.65f*binHz) || assigned[root.index]) continue;
            const auto& base=bins[root.index];
            std::vector<size_t> partials{root.index};
            int lowMatches=0,linked=0;
            bool lockedPair=false;
            std::vector<float> shares;
            for (int harmonic=2;harmonic<=24 && harmonic*root.hz<=5000;++harmonic) {
                const float target=harmonic*root.hz;
                const float tolerance=std::min(.18f*root.hz,.32f*binHz+.006f*target);
                const int k=int(std::lround(target/binHz));
                if (k>=n/2) break;
                const auto timing=motion(root,k,binHz);
                if (timing==Motion::independent && harmonic>4) continue;
                if (timing==Motion::linked && std::abs(target-k*binHz)<.42f*binHz) {
                    auto bin=std::lower_bound(bins.begin(),bins.end(),(k-.5f)*binHz,
                                             [](const Bin& b,float hz){return b.hz<hz;});
                    if (bin!=bins.end() && bin->hz<(k+.5f)*binHz && std::abs(bin->pan-base.pan)<.12f &&
                        bin->pcmPower>base.pcmPower*.0005f && bin->pcmPower<base.pcmPower*16) {
                        const auto index=size_t(bin-bins.begin());
                        if (!assigned[index] && treble[index]<.25f) {
                            // With only two peaks, require two independently
                            // resolved maxima and strong common motion.
                            lockedPair=root.hz<135 && harmonic<=5 && root.age>=7 &&
                                std::abs(bin->pan-base.pan)<.075f && bin->coherence>.85f &&
                                k>1 && k+1<n/2 && envelope[k]>envelope[k-1]+1.5f &&
                                envelope[k]>envelope[k+1]+1.5f;
                            partials.push_back(index);
                            ++linked;
                            shares.push_back(1);
                            if (harmonic<=4) ++lowMatches;
                            continue;
                        }
                    }
                }
                auto it=std::lower_bound(peaks.begin(),peaks.end(),target-tolerance,
                                         [](const Peak& p,float hz){return p.hz<hz;});
                for (;it!=peaks.end() && it->hz<=target+tolerance;++it) {
                    const auto& b=bins[it->index];
                    if (assigned[it->index] || std::abs(b.pan-base.pan)>.11f ||
                        b.pcmPower<base.pcmPower*.0005f || b.pcmPower>base.pcmPower*16) continue;
                    const auto link=comparePeaks(root,*it,harmonic,tolerance);
                    if (!link.compatible) continue;
                    if (link.moving || (std::min(root.age,it->age)>=5 && std::abs(it->hz-target)<.65f*tolerance))
                        ++linked;
                    shares.push_back(link.rootShare);
                    partials.push_back(it->index);
                    if (harmonic<=4) ++lowMatches;
                    break;
                }
            }
            const bool sparse=partials.size()==3 && linked==2 && lowMatches>=1;
            const bool pair=partials.size()==2 && lockedPair;
            if (!pair && !sparse && (partials.size()<4 || lowMatches<2)) continue;
            if (!pair && root.hz<85 && linked<2) continue;
            std::sort(shares.begin(),shares.end());
            const float rootShare=shares[shares.size()/2];
            auto& group=result.emplace_back();
            group.fundamentalHz=root.hz;
            for (auto index : partials) {
                // Include the Hann main lobe, leaving bins with independent
                // stereo placement and directional treble in their own masks.
                for (size_t i=index>2 ? index-2 : 0;i<std::min(bins.size(),index+3);++i) {
                    const auto& b=bins[i];
                    if (assigned[i] || std::abs(b.hz-bins[index].hz)>1.1f*binHz ||
                        std::abs(b.pan-base.pan)>.15f || treble[i]>=1) continue;
                    const bool nearRoot=std::abs(b.hz-root.hz)<.5f*root.hz;
                    assigned[i]=nearRoot ? rootShare : 1.f;
                    group.add(b,b.power*(1-treble[i])*assigned[i]);
                }
            }
        }
        lastPeaks=std::move(peaks);
        return result;
    }

    std::vector<Object> group(const std::vector<Bin>& bins) {
        StereoEnergy grid{}, residual{};
        Group directional[2];
        auto treble=trebleWeights(bins);
        std::vector<float> assigned(bins.size());
        auto tonal=harmonicGroups(bins,treble,assigned);
        for (size_t k=0;k<bins.size();++k) {
            const auto& b=bins[k];
            if (treble[k]>0) directional[b.pan>0].add(b,b.power*treble[k]);
            float f = bandFor(b.hz), p = panFor(b.pan);
            int fi = int(f), pi = int(p);
            for (int i = fi; i <= std::min(fi+1, bands-1); ++i)
                for (int j=pi;j<=std::min(pi+1,pans-1);++j) {
                    float power=b.power*(1-std::abs(f-i))*(1-std::abs(p-j));
                    grid[i*pans+j]+=power;
                    residual[i*pans+j]+=power*(1-treble[k])*(1-assigned[k]);
                }
        }
        const float memory=std::exp(-step/float(rate*.12));
        for (size_t i=0;i<grid.size();++i) stereoEnergy[i]=memory*stereoEnergy[i]+(1-memory)*grid[i];
        std::vector<Seed> cells;
        float peak = *std::max_element(grid.begin(), grid.end());
        for (int i=0;i<bands;++i) for (int j=0;j<pans;++j) {
            // Use recent energy to keep quieter repeating masks in place;
            // only the current bins below can contribute to a group's power.
            const auto k=i*pans+j;
            const float support=std::max(residual[k],std::min(residual[k]*2.f,.70f*stereoEnergy[k]));
            if (support>std::max(1e-10f,peak*.000006f)) cells.push_back({i,j,support});
        }
        std::stable_sort(cells.begin(), cells.end(), [](auto a, auto b) { return a.energy > b.energy; });
        auto distance = [&](float f, float p, Seed s) {
            float df = (s.band-f) / (3.6f * cfg.grouping);
            float dp = (s.pan-p) / ((s.band>=30 ? 1.9f : 3.f)*cfg.grouping);
            return df*df + dp*dp;
        };
        std::vector<Seed> seeds;
        auto addSeed=[&](Seed cell) {
            if (std::none_of(seeds.begin(),seeds.end(),[&](auto s){return distance(cell.band,cell.pan,s)<1;}))
                seeds.push_back(cell);
        };
        // Reserve measured peaks across bass, mids and treble at different
        // stereo positions before a loud centre can consume every mask.
        std::array<bool,12> represented{};
        for (auto cell : cells) {
            int region=3*registerOf(20*std::exp2(cell.band/4.f))+(cell.pan<8 ? 0 : cell.pan>12 ? 2 : 1);
            if (represented[region]) continue;
            represented[region]=true;
            addSeed(cell);
        }
        for (auto cell : cells) {
            if (seeds.size()>=maxTracks) break;
            addSeed(cell);
        }
        // A mask seed is local in pitch. Join adjoining seeds along a continuous
        // band of energy at the same pan before calculating spectral percentiles.
        // Spectral valleys separate registers even when their stereo placement agrees.
        std::vector<size_t> order(seeds.size()), groupOf(seeds.size());
        std::iota(order.begin(),order.end(),0);
        std::sort(order.begin(),order.end(),[&](size_t a,size_t b){
            return seeds[a].pan*bands+seeds[a].band < seeds[b].pan*bands+seeds[b].band;
        });
        for (size_t i=0;i<order.size();++i) {
            const auto index=order[i];
            groupOf[index]=index;
            if (i==0) continue;
            const auto prev=order[i-1];
            const auto& lo=seeds[prev]; const auto& hi=seeds[index];
            if (lo.pan!=hi.pan) continue;
            const float valley=.14f*std::min(lo.energy,hi.energy);
            bool continuous=true;
            for (int band=lo.band+1; band<hi.band; ++band)
                if (grid[band*pans+hi.pan]<valley) { continuous=false; break; }
            if (continuous) groupOf[index]=groupOf[prev];
        }
        std::vector<Group> groups(seeds.size());
        // Overlapping local masks. Normalisation preserves assigned TF power.
        for (size_t k=0;k<bins.size();++k) {
            const auto& b=bins[k];
            if (assigned[k]>=1 || treble[k]>=1) continue;
            std::array<float,maxTracks> weights{};
            float sum = 0, f = bandFor(b.hz), p = panFor(b.pan);
            for (size_t i = 0; i < seeds.size(); ++i) {
                float d = distance(f, p, seeds[i]);
                if (d < 2.4f) {
                    weights[i] = std::exp(-3.5f*d) * std::sqrt(seeds[i].energy);
                    sum += weights[i];
                }
            }
            if (sum > 0) for (size_t i = 0; i < groups.size(); ++i)
                if (weights[i] > sum*0.001f) groups[groupOf[i]].add(b, b.power * (1-treble[k]) * (1-assigned[k]) * weights[i]/sum);
        }
        std::vector<Object> objects;
        for (auto& group : tonal) groups.push_back(std::move(group));
        const auto directionalStart=groups.size();
        groups.push_back(std::move(directional[0]));
        groups.push_back(std::move(directional[1]));
        for (size_t index=0;index<groups.size();++index) {
            auto& g=groups[index];
            if (g.energy < std::max(1e-9f, peak * .00002f)) continue;
            Object o;
            if (index>=directionalStart) o.trebleSide=index==directionalStart ? -1 : 1;
            float tail = (1 - cfg.coverage) / 2;
            o.spectrum=g.spectrum;
            o.bins=std::make_shared<const Contributions>(std::move(g.contributions));
            o.fundamentalHz=g.fundamentalHz; o.peakShare=g.peak/g.energy;
            o.lowHz = percentile(g.freqs, tail); o.highHz = percentile(g.freqs, 1-tail);
            o.left = percentile(g.left, .05f); o.right = percentile(g.right, .95f);
            o.centreHz = std::exp2(g.logHz/g.energy); o.peakHz = g.peakHz;
            o.pan = g.pan/g.energy; o.coherence = g.coherence/g.energy; o.sideFraction = g.side/g.energy;
            o.lowFraction = g.low/g.energy; o.highFraction = g.high/g.energy;
            o.directPower = g.energy; o.levelDb = db(g.energy); o.rmsDbfs = db(g.pcmEnergy);
            objects.push_back(o);
        }
        return objects;
    }
    Frame track(std::vector<Object> objects) {
        for (auto& t : tracks) ++t.missed;
        const float dt = float(step / rate);
        referencePower *= std::exp(-dt / 0.85f);
        for (auto& o : objects) referencePower = std::max(referencePower, o.directPower);
        float loudest = -120;
        for (const auto& o : objects) loudest = std::max(loudest,o.rmsDbfs);
        const float registerRelease=std::exp(-dt/.45f);
        for (auto& p : registerPower) p*=registerRelease;
        for (auto& side : sideRegisterPower) for (auto& p : side) p*=registerRelease;
        for (const auto& o : objects) {
            auto& p=registerPower[registerOf(o.centreHz)];
            p=std::max(p,o.directPower);
            if (std::abs(o.pan)>.18f) {
                auto& side=sideRegisterPower[o.pan>0][registerOf(o.centreHz)];
                side=std::max(side,o.directPower);
            }
        }
        // Strongest groups have first choice of existing identities.
        std::stable_sort(objects.begin(), objects.end(), [](const auto& a, const auto& b){return a.levelDb > b.levelDb;});
        for (auto o : objects) {
            Track* best = nullptr;
            float bestCost = 1;
            for (auto& t : tracks) {
                if (!t.missed || o.trebleSide!=t.obj.trebleSide) continue;
                // A new residual under a pitched note must not inherit that
                // note's sustain and bass scores when a kick lands.
                if ((o.fundamentalHz>0)!=(t.obj.fundamentalHz>0)) continue;
                // Two lateral parts can share a register. A returning left
                // part should not silently inherit the right part's identity.
                if (o.pan*t.obj.pan<0 && std::abs(o.pan-t.obj.pan)>.28f
                    && std::min(std::abs(o.pan),std::abs(t.obj.pan))>.10f) continue;
                float cost = .025f*(t.missed-1) + std::abs(std::log2(o.centreHz/t.obj.centreHz)) / 0.85f
                    + std::abs(o.pan - t.obj.pan) / .48f;
                if (cost < bestCost) { bestCost = cost; best = &t; }
            }
            if (!best) {
                if (tracks.size() >= 2*maxTracks) continue;
                tracks.push_back({});
                best = &tracks.back();
                best->obj.id = nextId++;
                best->lowBase = o.lowFraction; best->highBase = o.highFraction;
            }
            auto& t = *best;
            float power = o.directPower;
            o.id = t.obj.id;
            o.belowLoudestDb = o.rmsDbfs-loudest;
            o.registerDb=std::min(0.f,o.levelDb-db(registerPower[registerOf(o.centreHz)]));
            if (std::abs(o.pan)>.18f)
                o.sideRegisterDb=std::min(0.f,o.levelDb-db(sideRegisterPower[o.pan>0][registerOf(o.centreHz)]));
            o.relativeDb = std::min(0.0f, db(power) - db(referencePower));
            const float precedingPeak = t.peakPower;
            t.peakPower = std::max(power, precedingPeak * std::exp(-dt/0.35f));
            float decay = unit(1 - power / std::max(power,t.peakPower));
            float diffuseness = (1-o.coherence) * (1-std::abs(o.pan));
            // A decay with diffuse energy strengthens the reflection hypothesis.
            // Dry envelopes can decay too, so decay alone has limited weight.
            float reflected = decay * (0.12f + 0.73f * diffuseness);
            float rebound = 0;
            if (t.troughHops * dt >= 0.03f && power > t.previousPower*1.25f && precedingPeak>0) {
                rebound = unit((power-t.previousPower)/precedingPeak);
                t.troughHops = 0;
            } else if (power < .45f*precedingPeak && (t.troughHops || power < t.previousPower)) {
                ++t.troughHops;
            } else {
                t.troughHops = 0;
            }
            o.delayedEvidence = std::max(rebound, t.obj.delayedEvidence * std::exp(-dt/.12f));
            o.reflectedPower = power * reflected; o.directPower = power - o.reflectedPower;
            o.lowLoss = unit(t.lowBase - o.lowFraction); o.highLoss = unit(t.highBase - o.highFraction);
            float drift = 1 - std::exp(-dt/1.5f);
            t.lowBase += drift*(o.lowFraction-t.lowBase); t.highBase += drift*(o.highFraction-t.highBase);
            o.confidence = unit(0.30f + 0.30f*unit(t.age*dt/0.18f) + 0.25f*unit(1+o.relativeDb/45));
            if (t.age) {
                float a = 1 - std::exp(-dt/.038f);
                o.left = std::lerp(t.obj.left, o.left, a); o.right = std::lerp(t.obj.right, o.right, a);
                o.centreHz = std::exp2(std::lerp(std::log2(t.obj.centreHz),std::log2(o.centreHz),a));
                float release = 1 - std::exp(-dt/.09f);
                o.relativeDb = std::lerp(t.obj.relativeDb,o.relativeDb,o.relativeDb > t.obj.relativeDb ? a : release);
            }
            const auto evidence=instrumentEvidence(t,o,dt,o.trebleSide ? trebleRhythm[o.trebleSide>0].strength : 0.f);
            for (size_t i=0;i<evidence.size();++i) {
                const float previous=t.obj.instrumentScores[i];
                const float tau=evidence[i]>previous ? .045f : .23f;
                o.instrumentScores[i]=std::lerp(previous,evidence[i],1-std::exp(-dt/tau));
            }
            t.obj = o; t.previousPower = power; ++t.age; t.missed = 0;
        }
        std::erase_if(tracks, [&](const Track& t){return t.missed * dt >= 0.14f;});
        Frame frame{time,{},energySample,stereoEnergy};
        for (auto& t : tracks) {
            Object o = t.obj;
            o.releasing = t.missed > 0;
            o.presence = 1 - unit(t.missed * dt / 0.14f);
            frame.objects.push_back(o);
        }
        return frame;
    }
    std::optional<Frame> push(const float* l, const float* r) {
        juce::ScopedNoDenormals noDenormals;
        time += step;
        future.push_back(track(group(analyseBins(l,r))));
        auto& point=future.back().percussion;
        point=percussion.measure(l,r,step,time);
        point.fluxSample=energySample; point.flux=flux;
        const auto futureHops = static_cast<std::int64_t>(rate * cfg.lookaheadMs / (1000 * step));
        if (time-future.front().sample < futureHops * step) return {};
        Frame out = std::move(future.front());
        future.pop_front();
        // Use only subsequent evidence for this identity inside the selected horizon.
        for (auto& o : out.objects) {
            float strongest = 0, delayed = o.delayedEvidence;
            bool uninterrupted=!o.releasing;
            float quietest=o.relativeDb;
            const auto confirmAfter=std::llround(rate*admissionSeconds(o.relativeDb));
            for (const auto& f : future) {
                auto it = std::find_if(f.objects.begin(), f.objects.end(), [&](auto& x){return x.id == o.id;});
                if (it == f.objects.end() || it->releasing) { uninterrupted=false; continue; }
                if (uninterrupted && o.confirmedDb<=-120) {
                    quietest=std::min(quietest,it->relativeDb);
                    uninterrupted=it->levelDb>=-78;
                    if (uninterrupted && f.sample-out.sample>=confirmAfter) o.confirmedDb=quietest;
                }
                float futurePower = it->reflectedPower + it->directPower;
                float support = unit(futurePower / std::max(1e-12f, (o.directPower+o.reflectedPower)*0.1f));
                strongest = std::max(strongest, support * it->reflectedPower/std::max(1e-12f,futurePower));
                delayed = std::max(delayed, support * it->delayedEvidence);
            }
            float total = o.directPower + o.reflectedPower;
            o.reflectedPower = std::max(o.reflectedPower, 0.6f * strongest * total);
            o.directPower = total - o.reflectedPower;
            o.delayedEvidence = delayed;
        }
        return out;
    }
};

Analyser::Analyser(double r, Config c, std::int64_t start) {
    if (!std::isfinite(r) || r < 1000 || r > 768000 || c.fftSize < 256 || c.fftSize > 8192
        || (c.fftSize & (c.fftSize-1)) || c.lookaheadMs < 0 || c.lookaheadMs > 1000
        || !(c.coverage >= .5f && c.coverage <= .99f) || !(c.grouping >= .5f && c.grouping <= 2))
        throw std::invalid_argument("Unsupported analysis configuration");
    impl = std::make_unique<Impl>(r,c,start);
}
Analyser::~Analyser() = default;
int Analyser::hop() const { return impl->step; }
std::optional<Frame> Analyser::push(const float* l,const float* r) { return impl->push(l,r); }
}
