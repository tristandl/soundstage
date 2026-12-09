#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace stage {
struct FrequencyRange { int low, high; };
inline constexpr std::array<FrequencyRange,3> percussionBands{{{2000,6000},{4000,12000},{8000,16000}}};
using BandSample = std::array<std::array<float,2>,percussionBands.size()>;
using LaneBands = std::array<std::array<float,3>,percussionBands.size()>;
struct PercussionPoint {
    std::int64_t sample{};
    LaneBands power{}; // L, R, (L-R)/2
    std::int64_t fluxSample{};
    LaneBands flux{};
};

// The history meter and listening monitor use the same pair of Butterworth filters.
class PercussionBank {
    struct Section {
        double b0{},b1{},b2{},a1{},a2{};
        std::array<double,2> z1{},z2{};
        void prepare(double rate,double cutoff,bool highpass) {
            const double w=2*std::numbers::pi*cutoff/rate;
            const double c=std::cos(w), norm=1/(1+std::sin(w)/std::sqrt(2.0));
            b0=.5*(highpass?1+c:1-c)*norm;
            b1=(highpass?-2:2)*b0; b2=b0;
            a1=-2*c*norm; a2=2*norm-1;
        }
        double sample(int ch,double x) {
            const double y=b0*x+z1[ch];
            z1[ch]=b1*x-a1*y+z2[ch]; z2[ch]=b2*x-a2*y;
            return y;
        }
    };
    struct Band { Section highpass,lowpass; bool enabled{}; };
    std::array<Band,percussionBands.size()> filters;
public:
    explicit PercussionBank(double rate) {
        for (size_t b=0;b<filters.size();++b) {
            const auto hz=percussionBands[b];
            if (hz.low>=.49*rate) continue;
            auto& filter=filters[b]; filter.enabled=true;
            filter.highpass.prepare(rate,hz.low,true);
            filter.lowpass.prepare(rate,std::min(double(hz.high),.49*rate),false);
        }
    }
    BandSample sample(float left,float right) {
        BandSample result{};
        for (size_t b=0;b<filters.size();++b) {
            auto& f=filters[b];
            if (!f.enabled) continue;
            result[b][0]=float(f.lowpass.sample(0,f.highpass.sample(0,left)));
            result[b][1]=float(f.lowpass.sample(1,f.highpass.sample(1,right)));
        }
        return result;
    }
    PercussionPoint measure(const float* left,const float* right,int n,std::int64_t end) {
        PercussionPoint point{end-n/2,{}};
        for (int i=0;i<n;++i) {
            auto values=sample(left[i],right[i]);
            for (size_t b=0;b<values.size();++b) {
                for (int ch=0;ch<2;++ch) point.power[b][ch]+=values[b][ch]*values[b][ch];
                const float sides=.5f*(values[b][0]-values[b][1]);
                point.power[b][2]+=sides*sides;
            }
        }
        for (auto& band : point.power) for (auto& power : band) power/=n;
        return point;
    }
};
}
