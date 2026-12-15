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
        Gains weights{};
        float pan,spread,leftGain,rightGain;
        Bounds bounds;
    };
    std::vector<Profile> profiles;
    Gains gain{};
    float requestedGain,currentGain,release;

    const Output mode;
    Impl(double sampleRate,const Target& target,Output choice):mode(choice) {
        requestedGain=currentGain=std::pow(10.f,target.gainDb/20.f);
        release=1.f-std::exp(-1.f/float(sampleRate*.10));
        for (int i=0;i<size;++i)
            window[i]=.5f-.5f*std::cos(2*std::numbers::pi_v<float>*i/size);
        for (const auto& mask:target.masks) {
            const float peak=*std::max_element(mask.shape.begin(),mask.shape.end());
            if (peak<=0) continue;
            auto& profile=profiles.emplace_back();
            profile.bounds=mask.bounds;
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
    void mask() {
        for (int k=1;k<size/2;++k) {
            const auto l=left.spectrum[k],r=right.spectrum[k];
            const float a=std::norm(l),b=std::norm(r);
            if (a+b<1.e-12f) { gain[k]=0; continue; }
            const float balance=4/std::numbers::pi_v<float>*std::atan2(std::sqrt(b),std::sqrt(a))-1;
            float best=0;
            for (const auto& p:profiles) {
                if (!p.weights[k] || balance<p.bounds.left || balance>=p.bounds.right) continue;
                const float distance=(balance-p.pan)/p.spread;
                const float direct=std::min(1.f,std::norm(p.leftGain*l+p.rightGain*r)/(a+b));
                const float likelihood=std::exp(-.5f*distance*distance)*(.12f+.88f*direct);
                best=std::max(best,p.weights[k]*likelihood);
            }
            // Take the union before smoothing so overlapping pieces never
            // double the output. Keep explicitly excluded bins silent.
            gain[k]=best>0 ? std::lerp(gain[k],best,best>gain[k] ? .92f : .70f) : 0.f;
        }
        for (int k=1;k<size/2;++k) {
            const float weight=gain[k]>0 ? .8f*gain[k]+.1f*(gain[k-1]+gain[k+1]) : 0.f;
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
void SpectralSolo::process(const float* left,const float* right,float* outL,float* outR) {
    impl->analyse(impl->left,left);
    impl->analyse(impl->right,right);
    impl->mask();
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
