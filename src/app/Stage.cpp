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
    // Fit both top edges when pitching the camera, including at the highest
    // elevation. The same projection puts each bar and its footprint on one vertical.
    const float pitch=juce::degreesToRadians(mapping.elevation);
    const float wall=std::cos(pitch), deck=.85f*std::sin(pitch);
    const float fit=h/std::max(wall,deck+wall*(1-mapping.perspective));
    auto project = [&](float pan,float freq,float z) {
        float scale=1-z*mapping.perspective;
        float yn=std::clamp(std::log2(freq/20.0f)/std::log2(1000.0f),0.0f,1.0f);
        return juce::Point<float>{cx+.5f*w*pan*scale, y1-fit*(deck*z+wall*scale*yn)};
    };
    auto line = [&](juce::Point<float> a,juce::Point<float> b,juce::Colour c,float weight=1.f) {
        g.setColour(c); g.drawLine({a,b},weight);
    };
    juce::Path floor;
    floor.startNewSubPath(project(-1,20,0)); floor.lineTo(project(1,20,0));
    floor.lineTo(project(1,20,1)); floor.lineTo(project(-1,20,1)); floor.closeSubPath();
    g.setColour(juce::Colour(0xff293d47)); g.fillPath(floor);
    const juce::Colour floorGrid{0xff42545f};
    for (float pan : {-1.f,-.75f,-.5f,-.25f,0.f,.25f,.5f,.75f,1.f}) {
        line(project(pan,20,0),project(pan,20,1),floorGrid);
        line(project(pan,20,1),project(pan,20000,1),ink::line.withAlpha(.48f));
    }
    for (float z : {0.f,.25f,.5f,.75f,1.f}) line(project(-1,20,z),project(1,20,z),floorGrid);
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
    line(far,{x1+2,far.y},ink::line.withAlpha(.60f));
    ink::text(g,"FAR",{x1+4,far.y-8,25,16},10,ink::muted);
    ink::text(g,"NEAR",{x1+4,y1-8,26,16},10,ink::muted);
    std::vector<const stage::Object*> order;
    for (auto& o : frame.objects) order.push_back(&o);
    std::stable_sort(order.begin(),order.end(),[this](auto* a,auto* b){return mappedDepth(*a)>mappedDepth(*b);});
    struct Glyph {
        const stage::Object* object;
        juce::Rectangle<float> bar;
        juce::Point<float> floorPoint;
        float depth, alpha;
    };
    std::vector<Glyph> glyphs;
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
        glyphs.push_back({obj,bar,project(o.pan,20,z).withX(bar.getCentreX()),z,
                          stage::opacity(o,mapping.opacityFloor,mapping.dynamicRange,mapping.opacityCurve)});
    }
    if (mapping.shadowStrength>0) {
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(floor);
        for (const auto& glyph : glyphs) {
            const auto& bar=glyph.bar;
            const float scale=1-glyph.depth*mapping.perspective;
            const float shadowH=scale*(5.f+8.f*std::sin(pitch));
            const float width=std::max(17.f*scale,bar.getWidth());
            juce::Rectangle<float> footprint(bar.getCentreX()-width*.5f,glyph.floorPoint.y-shadowH*.5f,width,shadowH);
            const float strength=mapping.shadowStrength*(.35f+.65f*glyph.alpha)*glyph.object->presence;
            g.setColour(juce::Colours::black.withAlpha(.24f*strength));
            g.fillEllipse(footprint.expanded(4,2));
            g.setColour(juce::Colours::black.withAlpha(.83f*strength));
            g.fillEllipse(footprint);
            if (glyph.object->id==selection) {
                g.setColour(ink::colour(selection).withAlpha(.68f*strength));
                g.drawEllipse(footprint,1.2f);
            }
        }
    }
    hits.clear();
    for (const auto& glyph : glyphs) {
        const auto& o=*glyph.object;
        const auto& bar=glyph.bar;
        auto c=ink::colour(o.id);
        if (selection==o.id) {
            if (mapping.shadowStrength>0) {
                const float dashes[]{3.f,4.f};
                g.setColour(c.withAlpha(.55f*o.presence*mapping.shadowStrength));
                g.drawDashedLine({{glyph.floorPoint.x,bar.getBottom()},glyph.floorPoint},dashes,2,1);
            }
            g.setColour(c.withAlpha(.7f*o.presence)); g.drawRoundedRectangle(bar.expanded(3),4,1);
        }
        g.setColour(c.withAlpha(glyph.alpha)); g.fillRoundedRectangle(bar,std::min(3.f,bar.getHeight()*.4f));
        line({bar.getX()+2,bar.getY()+1},{bar.getRight()-2,bar.getY()+1},juce::Colours::white.withAlpha(.25f*glyph.alpha));
        hits.emplace_back(o.id,bar.expanded(4));
    }
    g.setColour(ink::line); g.drawRoundedRectangle(area.reduced(.5f),9,1);
}
void Stage::mouseDown(const juce::MouseEvent& e) {
    for (auto i=hits.rbegin(); i!=hits.rend(); ++i)
        if (i->second.contains(e.position)) { if (onSelect) onSelect(i->first); return; }
}
