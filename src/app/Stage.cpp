#include "Stage.h"
#include "../core/SpectralGeometry.h"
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
namespace {
void paintBar(juce::Graphics& g, juce::Rectangle<float> bar, juce::Colour colour,
              float alpha, float depth, float haze) {
    // Nested half-step contours straddle the measured boundary. Normalising
    // their composite keeps the interior alpha tied to the level meter.
    const float fog=haze*std::sqrt(depth);
    colour=colour.interpolatedWith(juce::Colour(0xff9eaebc),fog*.78f);
    // Even a one-bin tone can carry a soft fringe. Keep it outside the
    // measured bar so narrow and wide intervals retain their distinct shapes.
    for (int ring=3;ring>0 && fog>.01f;--ring) {
        auto outer=bar.expanded(ring*1.7f*fog);
        juce::Path fringe;
        fringe.setUsingNonZeroWinding(false);
        fringe.addRoundedRectangle(outer,std::min(4.f,outer.getHeight()*.45f));
        fringe.addRoundedRectangle(bar,std::min(3.f,bar.getHeight()*.45f));
        g.setColour(colour.withAlpha(.09f*alpha*fog));
        g.fillPath(fringe);
    }
    const float feather=std::min(6.f*fog,.42f*std::min(bar.getWidth(),bar.getHeight()));
    const int layers=feather>.35f ? 6 : 1;
    float previous=0;
    for (int i=0;i<layers;++i) {
        const float u=(i+1.f)/layers;
        const float coverage=alpha*u;
        const float layerAlpha=(coverage-previous)/std::max(1e-5f,1-previous);
        const float pad=feather*(1-(2.f*i+1)/layers);
        auto contour=bar.expanded(pad);
        g.setColour(colour.withAlpha(std::clamp(layerAlpha,0.f,1.f)));
        g.fillRoundedRectangle(contour,std::min(3.f+fog,std::min(contour.getWidth(),contour.getHeight())*.45f));
        previous=coverage;
    }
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
        float scale=mapping.perspectiveView ? 1-z*mapping.perspective : 1;
        float yn=std::clamp(std::log2(freq/20.0f)/std::log2(1000.0f),0.0f,1.0f);
        return juce::Point<float>{cx+.5f*w*pan*scale, mapping.perspectiveView ? y1-fit*(deck*z+wall*scale*yn) : y1-h*yn};
    };
    auto line = [&](juce::Point<float> a,juce::Point<float> b,juce::Colour c,float weight=1.f) {
        g.setColour(c); g.drawLine({a,b},weight);
    };
    if (!mapping.perspectiveView && mapping.energyLayer>0) {
        // Each pixel holds measured energy before any source masks or display
        // gates. Limit local normalisation so quieter registers keep their detail.
        constexpr int cols=stage::panColumns, rows=stage::frequencyBands;
        juce::Image field(juce::Image::ARGB,cols,rows,true);
        const float peak=*std::max_element(frame.energy.begin(),frame.energy.end());
        const float range=28.f+.38f*sensitivity;
        for (int band=0;band<rows;++band) {
            auto row=frame.energy.begin()+band*cols;
            const float ref=std::max({1e-8f,peak*.04f,*std::max_element(row,row+cols)});
            for (int col=0;col<cols;++col) {
                const float db=10*std::log10(std::max(1e-12f,row[col])/ref);
                const float strength=std::clamp(1+db/range,0.f,1.f);
                field.setPixelAt(col,rows-1-band,juce::Colour(0xff5698c9).withAlpha(.45f*strength*strength));
            }
        }
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(juce::Rectangle<float>(x0,y0,w,h).toNearestInt());
        const float dx=w/(cols-1),dy=h/(4*std::log2(1000.f));
        g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
        g.setOpacity(1);
        g.drawImage(field,{x0-dx/2,y1-(rows-.5f)*dy,cols*dx,rows*dy});
    }
    juce::Path floor;
    if (mapping.perspectiveView) {
        floor.startNewSubPath(project(-1,20,0)); floor.lineTo(project(1,20,0));
        floor.lineTo(project(1,20,1)); floor.lineTo(project(-1,20,1)); floor.closeSubPath();
        g.setColour(juce::Colour(0xff293d47)); g.fillPath(floor);
        const juce::Colour floorGrid{0xff42545f};
        for (float pan : {-1.f,-.75f,-.5f,-.25f,0.f,.25f,.5f,.75f,1.f})
            line(project(pan,20,0),project(pan,20,1),floorGrid);
        for (float z : {0.f,.25f,.5f,.75f,1.f}) line(project(-1,20,z),project(1,20,z),floorGrid);
    }
    for (float pan : {-1.f,-.75f,-.5f,-.25f,0.f,.25f,.5f,.75f,1.f})
        line(project(pan,20,1),project(pan,20000,1),ink::line.withAlpha(.6f));
    for (float hz : {20.f,100.f,500.f,2000.f,10000.f,20000.f}) {
        auto front=project(-1,hz,0), back=project(-1,hz,1);
        line(back,project(1,hz,1),ink::line.withAlpha(.65f));
        if (mapping.perspectiveView) {
            line(front,back,ink::line.withAlpha(.7f));
            line(project(1,hz,1),project(1,hz,0),ink::line.withAlpha(.55f));
        }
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
    if (mapping.perspectiveView) {
        auto far=project(1,20,1);
        line(far,{x1+2,far.y},ink::line.withAlpha(.60f));
        ink::text(g,"FAR",{x1+4,far.y-8,25,16},10,ink::muted);
        ink::text(g,"NEAR",{x1+4,y1-8,26,16},10,ink::muted);
    } else {
        float legendY=area.getBottom()-12;
        ink::text(g,"DEPTH",{x0,legendY-8,45,16},10,ink::muted);
        ink::text(g,"Near",{x0+46,legendY-8,29,16},11,ink::paper);
        for (int i=0;i<4;++i)
            paintBar(g,{x0+78+25*i,legendY-4,18,8},ink::mint,.9f,i/3.f,mapping.haze);
        ink::text(g,"Far",{x0+180,legendY-8,28,16},11,ink::paper);
        if (mapping.energyLayer>0) {
            g.setColour(juce::Colour(0xff5698c9)); g.fillRoundedRectangle(x1-100,legendY-3,9,6,2);
            ink::text(g,"Stereo energy",{x1-86,legendY-8,86,16},11,ink::muted);
        }
    }
    std::vector<const stage::Object*> order;
    if (mapping.perspectiveView || mapping.energyLayer!=2)
        for (auto& o : frame.objects) order.push_back(&o);
    std::stable_sort(order.begin(),order.end(),[this](auto* a,auto* b){return mappedDepth(*a)>mappedDepth(*b);});
    struct Glyph {
        const stage::Object* object;
        juce::Rectangle<float> bar;
        juce::Point<float> floorPoint;
        float depth, alpha;
        juce::Point<float> balance;
    };
    std::vector<Glyph> glyphs;
    for (auto* obj : order) {
        auto& o=*obj;
        float z=mappedDepth(o), scale=mapping.perspectiveView ? 1-z*mapping.perspective : 1;
        float centre=mapping.peakCentre ? o.peakHz : o.centreHz;
        auto pt=project(o.pan,centre,z);
        auto left=project(std::clamp(o.pan+(o.left-o.pan)*mapping.width,-1.f,1.f),centre,z);
        auto right=project(std::clamp(o.pan+(o.right-o.pan)*mapping.width,-1.f,1.f),centre,z);
        float bw=std::max(right.x-left.x,10.f*scale);
        auto bounds=stage::spectralBounds(project(o.pan,o.highHz,z).y,project(o.pan,o.lowHz,z).y,
            pt.y,mapping.customHeight,mapping.height,mapping.minHeight*scale,mapping.maxHeight*scale);
        juce::Rectangle<float> bar((left.x+right.x-bw)*.5f,bounds.top,bw,bounds.bottom-bounds.top);
        auto reference=mapping.fixedReference ? std::optional<float>(mapping.referenceDbfs) : std::nullopt;
        glyphs.push_back({obj,bar,project(o.pan,20,z).withX(bar.getCentreX()),z,
                          stage::opacity(o,mapping.opacityFloor,mapping.dynamicRange,mapping.opacityCurve,reference),pt});
    }
    if (mapping.perspectiveView && mapping.shadowStrength>0) {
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
            if (mapping.perspectiveView && mapping.shadowStrength>0) {
                const float dashes[]{3.f,4.f};
                g.setColour(c.withAlpha(.55f*o.presence*mapping.shadowStrength));
                g.drawDashedLine({{glyph.floorPoint.x,bar.getBottom()},glyph.floorPoint},dashes,2,1);
            }
            const auto bracket=bar.expanded(4,3);
            const auto edge=ink::paper.withAlpha(.65f*o.presence);
            for (const auto x : {bracket.getX(),bracket.getRight()})
                line({x,bracket.getCentreY()-3},{x,bracket.getCentreY()+3},edge);
        }
        paintBar(g,bar,c,glyph.alpha,glyph.depth,mapping.haze);
        // Stereo extent can span both sides even with an off-centre balance.
        // The narrow mark locates the part inside its extent.
        float markingY=std::clamp(glyph.balance.y,bar.getY(),bar.getBottom());
        g.setColour(c.brighter(.55f).withAlpha(glyph.alpha));
        g.fillRoundedRectangle(glyph.balance.x-1.5f,markingY-3,3,6,1.5f);
        hits.emplace_back(o.id,bar.expanded(4));
    }
    if (pinned && (mapping.perspectiveView || mapping.energyLayer!=2)) {
        auto anchor=project(pinned->pan,mapping.peakCentre?pinned->peakHz:pinned->centreHz,mappedDepth(*pinned));
        const bool missing=std::none_of(order.begin(),order.end(),[&](auto* o){return o->id==pinned->id;});
        const bool held=missing || pinned->releasing;
        juce::String label="Part "+juce::String(pinned->id);
        if (held) label+=missing ? "  last seen" : "  held";
        const float tagWidth=held?116.f:70.f;
        auto tag=juce::Rectangle<float>(std::clamp(anchor.x+12,x0,x1-tagWidth),
                                       std::clamp(anchor.y-27,y0,y1-21),tagWidth,20);
        auto colour=held ? ink::muted : ink::colour(pinned->id);
        line(anchor,{std::clamp(anchor.x,tag.getX(),tag.getRight()),tag.getBottom()},colour);
        g.setColour(ink::background); g.fillRoundedRectangle(tag,3);
        g.setColour(colour); g.drawEllipse(anchor.x-3,anchor.y-3,6,6,1);
        ink::text(g,label,tag.reduced(4,0),12,colour,juce::Justification::centred);
    }
    g.setColour(ink::line); g.drawRoundedRectangle(area.reduced(.5f),9,1);
}
void Stage::mouseDown(const juce::MouseEvent& e) {
    for (auto i=hits.rbegin(); i!=hits.rend(); ++i)
        if (i->second.contains(e.position)) { if (onSelect) onSelect(i->first); return; }
}
