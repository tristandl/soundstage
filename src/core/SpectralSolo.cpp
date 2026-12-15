#include "SpectralSolo.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace stage {
SpectralSolo::Target::Target(const SongRegion& region) { add(region,{}); }
void SpectralSolo::Target::add(const SongRegion& region,Bounds bounds) {
    auto& mask=masks.emplace_back();
    mask.bounds=bounds;
    mask.notes=region.notes;
    mask.key=region.key;
    mask.pitched=region.texture!=Texture::general;
    auto& shape=mask.shape;
    // Retain the long-term profile but favour the chosen box when its
    // representative moment contains a more distinct partial.
    const auto local=spectralShape(region.passage);
    for (size_t i=0;i<shape.size();++i)
        shape[i]=.65f*region.shape[i]+.35f*local[i];
    mask.pan=std::clamp(.65f*region.pan+.35f*region.passage.pan,-1.f,1.f);
    mask.spread=std::clamp(.15f+.08f*(region.passage.right-region.passage.left),.15f,.30f);
    const int boost=region.passage.rmsDbfs>-120 ? std::clamp(int(std::round(-27.f-region.passage.rmsDbfs)),0,12) : 0;
    gainDb=masks.size()==1 ? boost : std::min(gainDb,boost);
}

struct SpectralSolo::Impl {
    static constexpr int fftOrder=11;
    static constexpr int size=1<<fftOrder;
    static_assert(size==4*hop);
    using Complex=std::complex<float>;
    using Window=std::array<float,size>;
    using Spectrum=std::array<Complex,size>;
    using Gains=std::array<float,size/2+1>;
    struct Channel {
        Window history{},overlap{};
        Spectrum spectrum{};
    };
    juce::dsp::FFT fft{fftOrder};
    Channel left,right;
    Spectrum work{};
    Window window{};
    struct Profile {
        Gains weights{},guided{};
        std::shared_ptr<const NoteTimeline> notes;
        int key{};
        bool pitched{};
        float pan,spread,leftGain,rightGain;
        Bounds bounds;
        Span span;
        bool active{};
    };
    // The two sides of a timing split share one parent spectral selection.
    // Smooth each selection before applying complementary time-varying
    // weights, so choosing both returns the original even at onsets.
    struct Layer {
        std::shared_ptr<const TimingSplit> model;
        std::array<std::vector<Profile>,2> profiles;
        std::array<Gains,2> gain{};
    };
    std::vector<Layer> layers;
    Gains own{},other{},combined{};
    const double rate;
    double origin{};
    std::int64_t inputSamples{};
    float requestedGain,currentGain,release;

    const Output mode;
    Impl(double sampleRate,const Target& target,Output choice):rate(sampleRate),mode(choice) {
        requestedGain=currentGain=std::pow(10.f,target.gainDb/20.f);
        release=1.f-std::exp(-1.f/float(sampleRate*.10));
        for (int i=0;i<size;++i)
            window[i]=.5f-.5f*std::cos(2*std::numbers::pi_v<float>*i/size);
        for (const auto& mask:target.masks) {
            const float peak=*std::max_element(mask.shape.begin(),mask.shape.end());
            if (peak<=0) continue;
            auto layer=std::find_if(layers.begin(),layers.end(),[&](auto& l){return l.model==mask.timing.model;});
            if (layer==layers.end()) {
                layers.emplace_back().model=mask.timing.model;
                layer=std::prev(layers.end());
            }
            auto& profile=layer->profiles[mask.timing.second].emplace_back();
            profile.bounds=mask.bounds;
            profile.span=mask.span;
            profile.notes=mask.notes;
            profile.key=mask.key;
            profile.pitched=mask.pitched;
            profile.pan=mask.pan;
            profile.spread=mask.spread;
            const float angle=(mask.pan+1)*std::numbers::pi_v<float>*.25f;
            profile.leftGain=std::cos(angle); profile.rightGain=std::sin(angle);
            for (int k=1;k<size/2;++k) {
                const float hz=float(k*sampleRate/size);
                if (hz<20 || hz>20000 || hz<mask.bounds.low || hz>=mask.bounds.high) continue;
                const float band=4*std::log2(hz/20);
                const int b=int(band);
                const float amplitude=std::lerp(mask.shape[b],mask.shape[b+1],band-b)/peak;
                profile.weights[k]=std::clamp((amplitude-.012f)/(.085f+amplitude)*1.1f,0.f,1.f);
            }
        }
    }
    void analyse(Channel& channel,const float* samples) {
        auto& input=channel.history;
        std::move(input.begin()+hop,input.end(),input.begin());
        std::copy_n(samples,hop,input.end()-hop);
        for (int i=0;i<size;++i) work[i]=window[i]*input[i];
        fft.perform(work.data(),channel.spectrum.data(),false);
    }
    // Use local evidence to follow the *current* note through the broad
    // song profile. Interpolate two adjacent scan hops at the centre of this
    // synthesis window, including after a seek or device-rate conversion.
    void guide(Profile& p,double seconds) {
        const auto& timeline=*p.notes;
        const auto& slices=timeline.slices;
        p.guided=p.weights;
        if (slices.empty()) return;
        const auto next=std::lower_bound(slices.begin(),slices.end(),seconds,
            [](const auto& frame,double time){return frame.seconds<time;});
        auto blend=[&](const NoteTimeline::Slice& frame) {
            const float t=float(1-std::abs(seconds-frame.seconds)/timeline.hopSeconds);
            if (t<=0 || frame.bins.empty()) return;
            own.fill(0); other.fill(0);
            float present=0;
            const double step=rate/size;
            const double width=std::max(step,timeline.binHz);
            for (const auto& b:frame.bins) {
                if (b.owner<0 && !p.pitched) continue;
                const bool mine=b.owner==p.key;
                const float side=std::clamp(1.f-(std::abs(b.pan-p.pan)-.12f)/.16f,0.f,1.f);
                if (side<=0) continue;
                if (mine) present=std::max(present,side);
                auto& dst=mine ? own : other;
                const int lo=std::max(1,int(std::ceil((b.hz-width)/step)));
                const int hi=std::min(size/2-1,int((b.hz+width)/step));
                for (int k=lo;k<=hi;++k) {
                    const float support=float(1-std::abs(b.hz-k*step)/width);
                    dst[k]=std::max(dst[k],support*side*b.share);
                }
            }
            // A short-lived tracking gap should not turn the audio into a
            // hard gate. In the absence of evidence, keep the original mask.
            const int end=std::min(size/2,2+int((5000+width)/step));
            for (int k=1;k<end;++k) {
                const float prior=p.weights[k]*(1-.93f*present)*(1-.96f*other[k]);
                p.guided[k]+=t*(std::max(own[k],prior)-p.weights[k]);
            }
        };
        if (next!=slices.end()) blend(*next);
        if (next!=slices.begin()) blend(*std::prev(next));
    }
    void select(std::vector<Profile>& profiles,Gains& gain,double seconds) {
        // Check ownership at the centre of the same window used for note
        // guidance. Overlap-add crossfades the handover over one FFT window.
        bool any=false;
        for (auto& p:profiles) {
            p.active=p.span.contains(std::max(0.,seconds));
            any|=p.active;
            if (p.active && p.notes) guide(p,seconds);
        }
        if (!any) { gain.fill(0); return; }
        for (int k=1;k<size/2;++k) {
            const auto l=left.spectrum[k],r=right.spectrum[k];
            const float a=std::norm(l),b=std::norm(r);
            if (a+b<1.e-12f) { gain[k]=0; continue; }
            const float balance=4/std::numbers::pi_v<float>*std::atan2(std::sqrt(b),std::sqrt(a))-1;
            float best=0;
            for (const auto& p:profiles) {
                if (!p.active) continue;
                const float weight=p.notes ? std::clamp(p.guided[k],0.f,1.f) : p.weights[k];
                if (weight<=0 || !p.bounds.includes(float(k*rate/size),balance)) continue;
                const float distance=(balance-p.pan)/p.spread;
                const float direct=std::min(1.f,std::norm(p.leftGain*l+p.rightGain*r)/(a+b));
                const float likelihood=std::exp(-.5f*distance*distance)*(.12f+.88f*direct);
                best=std::max(best,weight*likelihood);
            }
            // Take the union before smoothing so overlapping pieces never
            // double the output. Keep explicitly excluded bins silent.
            gain[k]=best>0 ? std::lerp(gain[k],best,best>gain[k] ? .92f : .70f) : 0.f;
        }
    }
    void mask(Contributions* selected) {
        const double seconds=origin+(inputSamples+hop-size/2)/rate;
        inputSamples+=hop;
        combined.fill(0);
        for (auto& layer:layers) {
            for (size_t side=0;side<2;++side)
                if (!layer.profiles[side].empty()) select(layer.profiles[side],layer.gain[side],seconds);
            const float activity=layer.model ? layer.model->activity(std::max(0.,seconds)) : 1;
            for (int k=1;k<size/2;++k) {
                const auto smooth=[k](const Gains& g) {
                    return g[k]>0 ? .8f*g[k]+.1f*(g[k-1]+g[k+1]) : 0.f;
                };
                float weight=smooth(layer.gain[0]);
                if (layer.model && (weight>0 || layer.gain[1][k]>0)) {
                    const float share=layer.model->share(float(k*rate/size),activity);
                    weight=std::lerp(smooth(layer.gain[1]),weight,share);
                }
                combined[k]=std::max(combined[k],weight);
            }
        }
        for (int k=1;k<size/2;++k) {
            const float weight=combined[k];
            if (selected && weight>0) {
                const float l=std::abs(left.spectrum[k]),r=std::abs(right.spectrum[k]);
                const float pan=4/std::numbers::pi_v<float>*std::atan2(r,l)-1;
                selected->push_back({float(k*rate/size),pan,weight*weight*(l*l+r*r)});
            }
            for (auto* ch : {&left,&right}) {
                ch->spectrum[k]*=mode==Output::remainder ? 1.f-weight : weight;
                ch->spectrum[size-k]=std::conj(ch->spectrum[k]);
            }
        }
    }
    void synthesize(Channel& channel,float* output) {
        if (mode!=Output::remainder) channel.spectrum[0]=channel.spectrum[size/2]=0;
        fft.perform(channel.spectrum.data(),work.data(),true);
        auto& sum=channel.overlap;
        // Four shifted squared Hann windows sum to 3/2 at every sample.
        for (int i=0;i<size;++i) sum[i]+=work[i].real()*window[i]*(2.f/3.f);
        std::copy_n(sum.begin(),hop,output);
        std::move(sum.begin()+hop,sum.end(),sum.begin());
        std::fill(sum.end()-hop,sum.end(),0.f);
    }
};
SpectralSolo::SpectralSolo(double rate,const Target& target,Output mode):impl(std::make_unique<Impl>(rate,target,mode)) {}
SpectralSolo::~SpectralSolo()=default;
void SpectralSolo::startAt(double seconds) { impl->origin=seconds; }
void SpectralSolo::process(const float* left,const float* right,float* outL,float* outR,Contributions* selected) {
    impl->analyse(impl->left,left);
    impl->analyse(impl->right,right);
    if (selected) selected->clear();
    impl->mask(selected);
    impl->synthesize(impl->left,outL);
    impl->synthesize(impl->right,outR);
    if (impl->mode!=Output::audition) return;
    // The selected sound can be very quiet in the master. Use the same gain
    // on both channels and recover slowly after an unexpectedly loud peak.
    for (int i=0;i<hop;++i) {
        const float peak=std::max(std::abs(outL[i]),std::abs(outR[i]));
        auto& g=impl->currentGain;
        g=std::lerp(g,impl->requestedGain,impl->release);
        if (peak*g>.89f) g=.89f/peak;
        outL[i]*=g;
        outR[i]*=g;
    }
}
}
