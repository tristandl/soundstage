#include "TimingSplit.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace stage {
namespace {
using Spectrum=TimingSplit::Spectrum;
using Pair=std::array<float,2>;
float band(float hz) {return std::clamp(16.f*std::log2(std::max(20.f,hz)/20),0.f,159.999f);}
// A small common floor lets frequencies missing from both templates
// follow their relative activity instead of abruptly vanishing.
float softShare(float a,float b,float first) {
    const float u=first*(.004f+a),v=(1-first)*(.004f+b);
    return u*u/(u*u+v*v);
}
float dot(const Spectrum& a,const Spectrum& b) {
    return std::inner_product(a.begin(),a.end(),b.begin(),0.f);
}
bool normalise(Spectrum& x) {
    const float length=std::sqrt(dot(x,x));
    if (length<1.e-9f) return false;
    for (auto& v:x) v/=length;
    return true;
}
// Exact non-negative least squares for two columns. If the unconstrained
// solution is outside the positive quadrant the closest point is on an axis.
Pair fit(float x,float y,float aa,float ab,float bb) {
    const float u=x*bb-y*ab,v=y*aa-x*ab;
    if (u<=0) return {0,y/std::max(1.e-12f,bb)};
    if (v<=0) return {x/std::max(1.e-12f,aa),0};
    const float d=std::max(1.e-12f,aa*bb-ab*ab);
    return {u/d,v/d};
}
}

void TimingSplit::accumulate(Spectrum& power,const Contributions& bins) {
    for (const auto& v:bins) {
        const float x=band(v.hz);
        const int k=int(x);
        power[k]+=v.power*(1-(x-k));
        power[k+1]+=v.power*(x-k);
    }
}
float TimingSplit::activity(double seconds) const {
    if (seconds<0 || balance.empty()) return .5f; // static inspection
    const double x=std::min(seconds/step,double(balance.size()-1));
    const auto i=size_t(x);
    return std::lerp(float(balance[i]),float(balance[std::min(i+1,balance.size()-1)]),float(x-i))/255;
}
float TimingSplit::share(float hz,float activityA) const {
    const float x=band(hz);
    const int i=int(x);
    return softShare(std::lerp(a[i],a[i+1],x-i),std::lerp(b[i],b[i+1],x-i),activityA);
}

TimingResult learnTiming(std::vector<Spectrum> power,double step,const std::function<bool()>& cancelled) {
    if (step<=0 || power.size()*step<2 || cancelled()) return {};
    // Work with magnitudes. Quiet occurrences should help define a sound
    // even if another occurrence is much louder.
    std::vector<float> levels;
    for (auto& frame:power) {
        const float level=std::sqrt(std::accumulate(frame.begin(),frame.end(),0.f));
        levels.push_back(level);
        if (level>0) for (auto& v:frame) v=std::sqrt(v)/level;
    }
    const float peak=*std::max_element(levels.begin(),levels.end());
    if (peak<=1.e-6f) return {};
    std::vector<size_t> active;
    for (size_t t=0;t<power.size();++t) if (levels[t]>.018f*peak) active.push_back(t);
    if (active.size()*step<1.2) return {};

    // Sample active moments throughout the file, bounding the cost of
    // training. Use the full resolution again for the final time course.
    const size_t count=std::min<size_t>(4096,active.size());
    auto frame=[&](size_t i)->const Spectrum& {return power[active[i*active.size()/count]];};
    Spectrum mean{};
    for (size_t i=0;i<count;++i)
        for (size_t k=0;k<mean.size();++k) mean[k]+=frame(i)[k]/count;
    // Start with opposite ends of the dominant variation in spectral shape.
    // A deterministic seed keeps A and B stable when the editor is reopened.
    Spectrum direction{};
    for (size_t k=0;k<direction.size();++k) direction[k]=std::sin(float(k+1)*1.37f);
    for (int iteration=0;iteration<12;++iteration) {
        if (cancelled()) return {};
        Spectrum next{};
        const float offset=dot(mean,direction);
        for (size_t i=0;i<count;++i) {
            const auto& s=frame(i);
            const float p=dot(s,direction)-offset;
            for (size_t k=0;k<s.size();++k) next[k]+=p*(s[k]-mean[k]);
        }
        if (!normalise(next)) return {};
        direction=next;
    }
    auto model=std::make_shared<TimingSplit>();
    model->step=step;
    auto& a=model->a;
    auto& b=model->b;
    for (size_t i=0;i<count;++i) {
        auto& dst=dot(frame(i),direction)>dot(mean,direction) ? a : b;
        for (size_t k=0;k<dst.size();++k) dst[k]+=frame(i)[k];
    }
    if (!normalise(a) || !normalise(b)) return {};
    // Rank-two non-negative matrix factorisation. Alternate between fitting
    // two activations per frame and two weights per frequency. Interleaved
    // partials can belong together even across several octaves.
    for (int iteration=0;iteration<18;++iteration) {
        if (cancelled()) return {};
        const float overlap=dot(a,b);
        if (overlap>.9999f) return {};
        float aa=0,ab=0,bb=0;
        Spectrum x{},y{};
        for (size_t i=0;i<count;++i) {
            const auto& s=frame(i);
            const auto [u,v]=fit(dot(s,a),dot(s,b),1,overlap,1);
            aa+=u*u; ab+=u*v; bb+=v*v;
            for (size_t k=0;k<s.size();++k) {x[k]+=u*s[k]; y[k]+=v*s[k];}
        }
        for (size_t k=0;k<a.size();++k) {
            const auto weights=fit(x[k],y[k],aa,ab,bb);
            a[k]=weights[0]; b[k]=weights[1];
        }
        if (!normalise(a) || !normalise(b)) return {};
    }
    const float overlap=dot(a,b);
    if (overlap>.88f) return {};
    // Order by average frequency only for naming. No hard boundary is used.
    float offset=0;
    for (size_t k=0;k<a.size();++k) offset+=k*(a[k]*a[k]-b[k]*b[k]);
    if (offset>0) std::swap(a,b);

    TimingResult result;
    result.levels.resize(power.size());
    model->balance.resize(power.size());
    double improvement=0,explained=0;
    normalise(mean);
    Pair strongest{};
    std::array<int,2> runs{},hits{};
    std::array<double,2> last{-10,-10};
    for (size_t i=0;i<power.size();++i) {
        if (i%256==0 && cancelled()) return {};
        const auto& s=power[i];
        const float x=dot(s,a),y=dot(s,b);
        const auto [u,v]=fit(x,y,1,overlap,1);
        const float fraction=u+v>0 ? u/(u+v) : .5f;
        model->balance[i]=std::uint8_t(std::round(fraction*255));
        const float level=levels[i]/peak;
        // Predict each solo's energy using the same soft weights as the
        // renderer. A frame can contain residual energy outside either
        // fitted template, so the coefficients alone can be misleading.
        Pair energy{};
        for (size_t k=0;k<s.size();++k) if (s[k]>0) {
            const float left=softShare(a[k],b[k],fraction);
            energy[0]+=s[k]*s[k]*left*left;
            energy[1]+=s[k]*s[k]*(1-left)*(1-left);
        }
        result.levels[i]={level*std::sqrt(energy[0]),level*std::sqrt(energy[1])};
        if (level<=.018f) continue;
        const float baseline=dot(s,mean);
        explained+=u*x+v*y;
        improvement+=u*x+v*y-baseline*baseline;
        if (fraction>.23f && fraction<.77f) continue;
        const int side=int(fraction<.5f);
        const double now=i*step;
        ++hits[side];
        if (now-last[side]>.16) ++runs[side];
        last[side]=now;
        const float merit=level*std::abs(u-v);
        if (merit>strongest[side]) {strongest[side]=merit; model->example[side]=now;}
    }
    // Reject small colour changes, isolated outliers and unrelated noise.
    // Each sound must recur with passages where it is independently audible.
    if (explained<.50*active.size() || improvement<.055*active.size()) return {};
    for (int i=0;i<2;++i)
        if (hits[i]*step<.24 || hits[i]<.025*active.size() || runs[i]<2) return {};

    // Compare whole listening windows. Pick one containing both patterns
    // and two where each stands out, with a loudness floor to avoid silence.
    const int width=std::min(int(power.size()),std::max(1,int(std::round(4./step))));
    std::vector<std::array<double,2>> windows;
    std::array<double,2> energy{};
    double maximum=0;
    for (int i=0;i<int(power.size());++i) {
        for (int side=0;side<2;++side) {
            const auto square=[&](int j) {const double v=result.levels[size_t(j)][side]; return v*v;};
            energy[side]+=square(i);
            if (i>=width) energy[side]-=square(i-width);
        }
        if (i+1<width) continue;
        windows.push_back(energy);
        maximum=std::max(maximum,energy[0]+energy[1]);
    }
    double best=-1;
    std::array<double,2> focus{-1,-1};
    for (size_t i=0;i<windows.size();++i) {
        const auto [left,right]=windows[i];
        const double merit=std::min(left,right);
        if (merit>best) {best=merit; result.comparison=i*step;}
        for (int side=0;side<2;++side) {
            const auto score=windows[i][side]/(windows[i][1-side]+.04*maximum);
            if (score>focus[side]) {focus[side]=score; result.focus[side]=i*step;}
        }
    }
    result.model=std::move(model);
    return result;
}
}
