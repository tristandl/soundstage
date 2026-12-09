#pragma once
#include <algorithm>
#include <cmath>

namespace stage {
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
