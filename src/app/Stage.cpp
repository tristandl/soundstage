#include "Stage.h"
#include <array>
#include <cmath>

namespace ink {
void text(juce::Graphics& g,juce::String s,juce::Rectangle<float> r,float size,juce::Colour c,
          juce::Justification j,bool bold) {
    g.setColour(c);
    g.setFont(juce::FontOptions(size,bold ? juce::Font::bold : juce::Font::plain));
    g.drawText(s,r,j,true);
}
juce::String frequency(float hz) {
    return hz >= 1000 ? juce::String(hz/1000,hz < 10000 ? 1 : 0) + " kHz" : juce::String(juce::roundToInt(hz))+" Hz";
}
juce::Colour colour(int id) {
    constexpr std::array<juce::uint32,6> palette{0xff91dbcd,0xffedbd79,0xff9cb7f2,0xffc4a9eb,0xff7ed0e2,0xffefb7a1};
    return juce::Colour(palette[size_t(id-1)%palette.size()]);
}
}
float Stage::mappedDepth(const stage::Object& o) const {
    return std::clamp(mapping.depthRange*std::pow(stage::depth(o,mapping.weights),mapping.depthCurve),0.0f,1.0f);
}
void Stage::paint(juce::Graphics& g) {
    auto area=getLocalBounds().toFloat();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff192733),area.getCentreX(),0,
                      juce::Colour(0xff0f171f),area.getCentreX(),area.getBottom(),false));
    g.fillRoundedRectangle(area,9);
    const float x0=58, x1=area.getWidth()-31, y0=36, y1=area.getHeight()-59;
    const float cx=(x0+x1)/2, h=y1-y0, w=x1-x0;
    auto project = [&](float pan,float freq,float z) {
        float scale=1-z*mapping.perspective;
        float yn=std::clamp(std::log2(freq/20.0f)/std::log2(1000.0f),0.0f,1.0f);
        return juce::Point<float>{cx+.5f*w*pan*scale, y1-z*h*mapping.angle*.40f-h*scale*yn};
    };
    auto line = [&](juce::Point<float> a,juce::Point<float> b,juce::Colour c,float weight=1.f) {
        g.setColour(c); g.drawLine({a,b},weight);
    };
    juce::Path floor;
    floor.startNewSubPath(project(-1,20,0)); floor.lineTo(project(1,20,0));
    floor.lineTo(project(1,20,1)); floor.lineTo(project(-1,20,1)); floor.closeSubPath();
    g.setColour(juce::Colour(0xff253b43).withAlpha(.45f)); g.fillPath(floor);
    for (float pan : {-1.f,-.75f,-.5f,-.25f,0.f,.25f,.5f,.75f,1.f}) {
        line(project(pan,20,0),project(pan,20,1),ink::line);
        line(project(pan,20,1),project(pan,20000,1),ink::line.withAlpha(.48f));
    }
    for (float z : {0.f,.25f,.5f,.75f,1.f}) line(project(-1,20,z),project(1,20,z),ink::line);
    for (float hz : {20.f,100.f,500.f,2000.f,10000.f,20000.f}) {
        auto front=project(-1,hz,0), back=project(-1,hz,1);
        line(front,back,ink::line.withAlpha(.7f)); line(back,project(1,hz,1),ink::line.withAlpha(.65f));
        line(project(1,hz,1),project(1,hz,0),ink::line.withAlpha(.55f));
        ink::text(g, hz>=1000 ? juce::String(int(hz/1000))+"k" : juce::String(int(hz)),
                  {2,front.y-8,x0-12,16},12,ink::muted,juce::Justification::centredRight);
    }
    for (float pan : {-1.f,1.f}) line(project(pan,20,0),project(pan,20000,0),ink::line);
    ink::text(g,"Hz",{10,5,40,20},11,ink::muted,juce::Justification::centredRight);
    for (int p : {-1,0,1}) {
        auto pt=project(float(p),20,0);
        ink::text(g,p<0 ? "LEFT" : (p==0 ? "CENTRE" : "RIGHT"),{pt.x-28,pt.y+8,56,18},11,
                  ink::muted,juce::Justification::centred);
    }
    auto far=project(1,20,1);
    ink::text(g,"FAR",{far.x+6,far.y-17,38,15},10,ink::muted);
    ink::text(g,"NEAR",{x1-22,y1-20,42,16},10,ink::muted,juce::Justification::centredRight);
    std::vector<const stage::Object*> order;
    for (auto& o : frame.objects) order.push_back(&o);
    std::stable_sort(order.begin(),order.end(),[this](auto* a,auto* b){return mappedDepth(*a)>mappedDepth(*b);});
    hits.clear();
    for (auto* obj : order) {
        auto& o=*obj;
        float z=mappedDepth(o), scale=1-z*mapping.perspective;
        float centre=mapping.peakCentre ? o.peakHz : o.centreHz;
        auto pt=project(o.pan,centre,z);
        auto left=project(std::clamp(o.pan+(o.left-o.pan)*mapping.width,-1.f,1.f),centre,z);
        auto right=project(std::clamp(o.pan+(o.right-o.pan)*mapping.width,-1.f,1.f),centre,z);
        float bw=std::max(right.x-left.x,10.f*scale);
        float total=(project(o.pan,o.lowHz,z).y-project(o.pan,o.highHz,z).y)*mapping.height;
        float bh=std::clamp(total,mapping.minHeight*scale,std::max(mapping.minHeight,mapping.maxHeight)*scale);
        float upper = project(o.pan,o.highHz,z).y;
        float lower = project(o.pan,o.lowHz,z).y;
        float above = lower-upper > .01f ? std::clamp((pt.y-upper)/(lower-upper),0.f,1.f) : .5f;
        juce::Rectangle<float> bar((left.x+right.x-bw)*.5f,pt.y-above*bh,bw,bh);
        auto c=ink::colour(o.id);
        float alpha=stage::opacity(o,mapping.opacityFloor,mapping.dynamicRange,mapping.opacityCurve);
        if (selection==o.id) {
            line({pt.x,bar.getBottom()},project(o.pan,20,z),c.withAlpha(.24f));
            g.setColour(c.withAlpha(.7f*o.presence)); g.drawRoundedRectangle(bar.expanded(3),4,1);
        }
        g.setColour(c.withAlpha(alpha)); g.fillRoundedRectangle(bar, std::min(3.0f,bh*.4f));
        line({bar.getX()+2,bar.getY()+1},{bar.getRight()-2,bar.getY()+1},juce::Colours::white.withAlpha(.25f*alpha));
        hits.emplace_back(o.id,bar.expanded(4));
    }
    g.setColour(ink::line); g.drawRoundedRectangle(area.reduced(.5f),9,1);
}
void Stage::mouseDown(const juce::MouseEvent& e) {
    for (auto i=hits.rbegin(); i!=hits.rend(); ++i)
        if (i->second.contains(e.position)) { if (onSelect) onSelect(i->first); return; }
}
