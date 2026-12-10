#pragma once
#include "Analysis.h"
#include <algorithm>
#include <cmath>

namespace stage {
// Quarter-octave cells have a half-band margin on either side of their centre.
inline float bandEdgeHz(int edge) {
    return std::clamp(20.f*std::exp2((edge-.5f)/4.f),20.f,20000.f);
}
inline bool bandVisible(float power, float peak) {
    return power>=std::max(1e-8f,peak*.001f);
}
// Odds scaling expands the centre continuously while fixing centre and hard pan.
inline float displayPan(float balance,float spread) {
    const float p=std::abs(balance);
    return std::copysign(spread*p/(1+(spread-1)*p),balance);
}
struct DepthAxis {
    float left, right;
    float maxWidth() const { return std::min(100.f,(right-left)*.20f); }
    float x(float depth) const { return std::lerp(left+maxWidth()/2,right-maxWidth()/2,depth); }
    float width(float level) const { return std::lerp(3.f,maxWidth(),level); }
};
struct VerticalBounds { float top, bottom; };

// Inputs are already projected at the object's depth. Only a subpixel-thin
// interval needs a one-pixel stroke to remain visible.
inline VerticalBounds spectralBounds(float top, float bottom, float centre, bool custom,
                                     float gain, float minimum, float maximum) {
    if (!custom) {
        const float extra=.5f*std::max(0.f,1.f-(bottom-top));
        return {top-extra,bottom+extra};
    }
    float span=bottom-top;
    float above=span>.01f ? std::clamp((centre-top)/span,0.f,1.f) : .5f;
    float height=std::clamp(span*gain,minimum,std::max(minimum,maximum));
    return {centre-above*height,centre+(1-above)*height};
}
}
