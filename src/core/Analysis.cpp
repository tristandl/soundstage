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
float unit(float x) { return std::clamp(x, 0.0f, 1.0f); }
float db(float x) { return 10.0f * std::log10(std::max(x, 1.0e-12f)); }
constexpr int bands=frequencyBands, pans=panColumns, maxTracks=24;
int registerOf(float hz) { return hz<250 ? 0 : hz<1200 ? 1 : hz<3500 ? 2 : 3; }
struct Bin { float hz, power, pan, width, coherence, side, pcmPower, sustainedPan; };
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
    std::vector<Weighted> freqs, left, right;
    float energy{}, pcmEnergy{}, logHz{}, pan{}, coherence{}, side{}, low{}, high{}, peak{}, peakHz{};
    void add(const Bin& b, float e) {
        energy += e;
        pcmEnergy += b.pcmPower * (e/b.power);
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
struct Track {
    Object obj;
    float previousPower{}, peakPower{}, lowBase{}, highBase{};
    int age{}, missed{}, troughHops{};
};
}

float depth(const Object& o, const DepthWeights& w) {
    const float reflected = o.reflectedPower / std::max(1.0e-12f, o.reflectedPower + o.directPower);
    const float distance = w.reflection * reflected + w.delay * o.delayedEvidence
        + w.level * unit(-o.relativeDb / 36.0f) + w.lowLoss * o.lowLoss + w.highLoss * o.highLoss;
    return unit(distance);
}
float opacity(const Object& o, float floor, float rangeDb, float curve, std::optional<float> reference) {
    const auto meter=o.displayMeter.value_or(MeterLevels{o.rmsDbfs,o.belowLoudestDb});
    const float level=reference ? meter.absoluteDb-*reference : meter.relativeDb;
    float t = unit(1 + level / std::max(1.0f, rangeDb));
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
    StereoEnergy stereoEnergy{};
    std::array<std::array<float,bands>,2> trebleMemory{};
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
            float pan = (std::sqrt(b)-std::sqrt(a)) / (std::sqrt(b)+std::sqrt(a));
            float coh = unit(std::norm(cross[k]) / std::max(1e-20f, autoL[k]*autoR[k]));
            float side = unit(0.5f - ab.real() / (a + b));
            float extent = (1 - std::abs(pan)) * std::max(std::sqrt(1 - coh), std::max(0.0f, 2*side - 1));
            const float lMean=std::sqrt(autoL[k]),rMean=std::sqrt(autoR[k]);
            bins.push_back({hz,energy,pan,extent,coh,side,pcmPower,(rMean-lMean)/(rMean+lMean)});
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

    std::vector<Object> group(const std::vector<Bin>& bins) {
        StereoEnergy grid{}, residual{};
        Group directional[2];
        auto treble=trebleWeights(bins);
        for (size_t k=0;k<bins.size();++k) {
            const auto& b=bins[k];
            if (treble[k]>0) directional[b.pan>0].add(b,b.power*treble[k]);
            float f = bandFor(b.hz), p = panFor(b.pan);
            int fi = int(f), pi = int(p);
            for (int i = fi; i <= std::min(fi+1, bands-1); ++i)
                for (int j=pi;j<=std::min(pi+1,pans-1);++j) {
                    float power=b.power*(1-std::abs(f-i))*(1-std::abs(p-j));
                    grid[i*pans+j]+=power;
                    residual[i*pans+j]+=power*(1-treble[k]);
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
            if (treble[k]>=1) continue;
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
                if (weights[i] > sum*0.001f) groups[groupOf[i]].add(b, b.power * (1-treble[k]) * weights[i]/sum);
        }
        std::vector<Object> objects;
        groups.push_back(std::move(directional[0]));
        groups.push_back(std::move(directional[1]));
        for (size_t index=0;index<groups.size();++index) {
            auto& g=groups[index];
            if (g.energy < std::max(1e-9f, peak * .00002f)) continue;
            Object o;
            if (index>=seeds.size()) o.trebleSide=index==seeds.size() ? -1 : 1;
            float tail = (1 - cfg.coverage) / 2;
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
        for (auto& p : registerPower) p*=std::exp(-dt/.45f);
        for (const auto& o : objects) {
            auto& p=registerPower[registerOf(o.centreHz)];
            p=std::max(p,o.directPower);
        }
        // Strongest groups have first choice of existing identities.
        std::stable_sort(objects.begin(), objects.end(), [](auto a, auto b){return a.levelDb > b.levelDb;});
        for (auto o : objects) {
            Track* best = nullptr;
            float bestCost = 1;
            for (auto& t : tracks) {
                if (!t.missed || o.trebleSide!=t.obj.trebleSide) continue;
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
