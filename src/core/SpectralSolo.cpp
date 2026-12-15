#include "SpectralSolo.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace stage {
SpectralSolo::Target::Target(const SongRegion& region) {
    // Retain the long-term profile but favour the chosen box when its
    // representative moment contains a more distinct partial.
    const auto local=spectralShape(region.passage);
    for (size_t i=0;i<shape.size();++i)
        shape[i]=.65f*region.shape[i]+.35f*local[i];
    pan=std::clamp(.65f*region.pan+.35f*region.passage.pan,-1.f,1.f);
    spread=std::clamp(.15f+.08f*(region.passage.right-region.passage.left),.15f,.30f);
    if (region.passage.rmsDbfs>-120)
        gainDb=std::clamp(int(std::round(-27.f-region.passage.rmsDbfs)),0,12);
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
    Gains profile{},gain{};
    float pan,spread,leftGain,rightGain;
    float requestedGain,currentGain,release;

    Impl(double sampleRate,const Target& target) : pan(target.pan),spread(target.spread) {
        requestedGain=currentGain=std::pow(10.f,target.gainDb/20.f);
        release=1.f-std::exp(-1.f/float(sampleRate*.10));
        const float angle=(pan+1)*std::numbers::pi_v<float>*.25f;
        leftGain=std::cos(angle); rightGain=std::sin(angle);
        for (int i=0;i<size;++i)
            window[i]=.5f-.5f*std::cos(2*std::numbers::pi_v<float>*i/size);
        const float peak=*std::max_element(target.shape.begin(),target.shape.end());
        if (peak<=0) return;
        for (int k=1;k<size/2;++k) {
            const float hz=float(k*sampleRate/size);
            if (hz<20 || hz>20000) continue;
            const float band=4*std::log2(hz/20);
            const int b=int(band);
            const float amplitude=std::lerp(target.shape[b],target.shape[b+1],band-b)/peak;
            // Compress the template so quieter partials can survive while
            // unsupported gaps in the object's spectrum stay dark.
            profile[k]=std::clamp((amplitude-.012f)/(.085f+amplitude)*1.1f,0.f,1.f);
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
            if (profile[k]==0) continue;
            const auto l=left.spectrum[k],r=right.spectrum[k];
            const float a=std::norm(l),b=std::norm(r);
            if (a+b<1.e-12f) { gain[k]=0; continue; }
            // Compare this bin with the selected constant-power panner.
            // Phase-inconsistent stereo bleed gets less weight even if its
            // left and right magnitudes happen to have the expected ratio.
            const float balance=4/std::numbers::pi_v<float>*std::atan2(std::sqrt(b),std::sqrt(a))-1;
            const float distance=(balance-pan)/spread;
            const float direct=std::min(1.f,std::norm(leftGain*l+rightGain*r)/(a+b));
            const float likelihood=std::exp(-.5f*distance*distance)*(.12f+.88f*direct);
            gain[k]=std::lerp(gain[k],likelihood,likelihood>gain[k] ? .92f : .70f);
        }
        for (int k=1;k<size/2;++k) {
            const float weight=profile[k]*(.8f*gain[k]+.1f*(gain[k-1]+gain[k+1]));
            for (auto* ch : {&left,&right}) {
                ch->spectrum[k]*=weight;
                ch->spectrum[size-k]=std::conj(ch->spectrum[k]);
            }
        }
    }
    void synthesize(Channel& channel,float* output) {
        channel.spectrum[0]=channel.spectrum[size/2]=0;
        fft.perform(channel.spectrum.data(),work.data(),true);
        auto& sum=channel.overlap;
        // Four shifted squared Hann windows sum to 3/2 at every sample.
        for (int i=0;i<size;++i) sum[i]+=work[i].real()*window[i]*(2.f/3.f);
        std::copy_n(sum.begin(),hop,output);
        std::move(sum.begin()+hop,sum.end(),sum.begin());
        std::fill(sum.end()-hop,sum.end(),0.f);
    }
};
SpectralSolo::SpectralSolo(double rate,const Target& target):impl(std::make_unique<Impl>(rate,target)) {}
SpectralSolo::~SpectralSolo()=default;
void SpectralSolo::process(const float* left,const float* right,float* outL,float* outR) {
    impl->analyse(impl->left,left);
    impl->analyse(impl->right,right);
    impl->mask();
    impl->synthesize(impl->left,outL);
    impl->synthesize(impl->right,outR);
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
