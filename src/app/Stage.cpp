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
    constexpr std::array<juce::uint32,12> palette{
        0xff91dbcd,0xffedbd79,0xff9cb7f2,0xffc4a9eb,0xff7ed0e2,0xffefb7a1,
        0xfff69fb7,0xffc5d68b,0xff80bedd,0xffe4cf9b,0xffa2e4ad,0xffdfa9dc};
    return juce::Colour(palette[size_t(id-1)%palette.size()]);
}
}
namespace {
using Point=juce::Point<float>;
using Rect=juce::Rectangle<float>;

juce::Colour frequencyColour(float hz) {
    static const std::array<juce::Colour,4> colours{juce::Colour(0xfff6ac64),juce::Colour(0xffe4d879),
                                                  juce::Colour(0xff57d6ce),juce::Colour(0xffbe9afa)};
    const float decade=std::clamp(std::log10(hz/20.f),0.f,3.f);
    const int index=std::min(2,int(decade));
    return colours[index].interpolatedWith(colours[index+1],decade-index);
}
void frequencyStripe(juce::Graphics& g,Rect area,float low,float high,float alpha) {
    // Insert decade stops inside the interval so a wide band's colour always
    // agrees with the axis, even when custom height changes its pixel span.
    auto colour=[&](float hz){return frequencyColour(hz).withAlpha(alpha);};
    juce::ColourGradient gradient(colour(low),area.getBottomLeft(),colour(high),area.getTopLeft(),false);
    for (float hz : {200.f,2000.f})
        if (hz>low && hz<high) gradient.addColour(std::log(hz/low)/std::log(high/low),colour(hz));
    g.setGradientFill(gradient); g.fillRect(area);
}

juce::Path quad(Point a, Point b, Point c, Point d) {
    juce::Path path;
    path.startNewSubPath(a); path.lineTo(b); path.lineTo(c); path.lineTo(d); path.closeSubPath();
    return path;
}
void paintPrism(juce::Graphics& g, Rect front, Rect back, juce::Colour colour, float alpha,
                float fog, juce::Path& hit) {
    colour=colour.interpolatedWith(juce::Colour(0xff9eaebc),fog*.78f);
    auto face=[&](Point a,Point b,Point c,Point d,juce::Colour tint) {
        auto path=quad(a,b,c,d);
        g.setColour(tint.withAlpha(alpha)); g.fillPath(path);
        g.setColour(tint.brighter(.38f).withAlpha(alpha*(.85f-.45f*fog)));
        g.strokePath(path,juce::PathStrokeType(1));
        hit.addPath(path);
    };
    if (back.getX()<front.getX())
        face(front.getTopLeft(),back.getTopLeft(),back.getBottomLeft(),front.getBottomLeft(),colour.darker(.55f));
    if (back.getRight()>front.getRight())
        face(front.getTopRight(),back.getTopRight(),back.getBottomRight(),front.getBottomRight(),colour.darker(.55f));
    if (back.getY()<front.getY())
        face(front.getTopLeft(),back.getTopLeft(),back.getTopRight(),front.getTopRight(),colour.brighter(.55f));
    if (back.getBottom()>front.getBottom())
        face(front.getBottomLeft(),back.getBottomLeft(),back.getBottomRight(),front.getBottomRight(),colour.darker(.35f));
    g.setColour(colour.withAlpha(alpha));
    g.fillRect(front);
    g.setColour(colour.brighter(.48f).withAlpha(alpha));
    g.drawRect(front,1);
    hit.addRectangle(front.expanded(2));
}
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
    const bool perspective=mapping.view==StageView::perspective;
    const bool levelView=mapping.view==StageView::levelDepth;
    const bool plane=mapping.view==StageView::frequency;
    const float x0=58, x1=area.getWidth()-31, y0=36, y1=area.getHeight()-59;
    const stage::DepthAxis depthAxis{x0,x1};
    const float cx=(x0+x1)/2, h=y1-y0, w=x1-x0;
    // Fit both top edges when pitching the camera, including at the highest
    // elevation. The same projection puts each bar and its footprint on one vertical.
    const float pitch=juce::degreesToRadians(mapping.elevation);
    const float wall=std::cos(pitch), deck=.85f*std::sin(pitch);
    const float fit=h/std::max(wall,deck+wall*(1-mapping.perspective));
    auto project = [&](float pan,float freq,float z) {
        float scale=perspective ? 1-z*mapping.perspective : 1;
        float yn=std::clamp(std::log2(freq/20.0f)/std::log2(1000.0f),0.0f,1.0f);
        return juce::Point<float>{levelView ? depthAxis.x(z) : cx+.5f*w*pan*scale, perspective ? y1-fit*(deck*z+wall*scale*yn) : y1-h*yn};
    };
    auto partPoint=[&](float pan,float freq,float z) {
        return project(stage::displayPan(pan,mapping.panSpread),freq,z);
    };
    auto line = [&](juce::Point<float> a,juce::Point<float> b,juce::Colour c,float weight=1.f) {
        g.setColour(c); g.drawLine({a,b},weight);
    };
    if (plane && mapping.energyLayer>0) {
        // Each pixel holds measured energy before any source masks or display
        // gates. Limit local normalisation so quieter registers keep their detail.
        constexpr int cols=stage::panColumns, rows=stage::frequencyBands;
        // Resample the ungrouped field on the same pan scale as the object marks.
        constexpr int pixels=101;
        juce::Image field(juce::Image::ARGB,pixels,rows,true);
        const float peak=*std::max_element(frame.energy.begin(),frame.energy.end());
        const float range=28.f+.38f*sensitivity;
        for (int band=0;band<rows;++band) {
            auto row=frame.energy.begin()+band*cols;
            const float ref=std::max({1e-8f,peak*.04f,*std::max_element(row,row+cols)});
            for (int x=0;x<pixels;++x) {
                const float rawPan=stage::displayPan(2.f*x/(pixels-1)-1,1.f/mapping.panSpread);
                const float col=std::clamp((rawPan+1)*.5f*(cols-1),0.f,float(cols-1));
                const int i=int(col);
                const float power=std::lerp(row[i],row[std::min(i+1,cols-1)],col-i);
                const float db=10*std::log10(std::max(1e-12f,power)/ref);
                const float strength=std::clamp(1+db/range,0.f,1.f);
                const auto tint=monitor.solos.empty() ? juce::Colour(0xff5698c9) : juce::Colour(0xff6e7880);
                field.setPixelAt(x,rows-1-band,tint.withAlpha((monitor.solos.empty() ? .45f : .17f)*strength*strength));
            }
        }
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(juce::Rectangle<float>(x0,y0,w,h).toNearestInt());
        const float dx=w/(pixels-1),dy=h/(4*std::log2(1000.f));
        g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
        g.setOpacity(1);
        g.drawImage(field,{x0-dx/2,y1-(rows-.5f)*dy,pixels*dx,rows*dy});
    }
    juce::Path floor;
    if (perspective) {
        floor.startNewSubPath(project(-1,20,0)); floor.lineTo(project(1,20,0));
        floor.lineTo(project(1,20,1)); floor.lineTo(project(-1,20,1)); floor.closeSubPath();
        g.setColour(juce::Colour(0xff293d47)); g.fillPath(floor);
        const juce::Colour floorGrid{0xff42545f};
        for (float pan : {-1.f,-.75f,-.5f,-.25f,0.f,.25f,.5f,.75f,1.f})
            line(project(pan,20,0),project(pan,20,1),floorGrid);
        for (float z : {0.f,.25f,.5f,.75f,1.f}) line(project(-1,20,z),project(1,20,z),floorGrid);
    }
    for (float p : {-1.f,-.75f,-.5f,-.25f,0.f,.25f,.5f,.75f,1.f}) {
        const float z=(p+1)*.5f;
        line(project(p,20,levelView?z:1),project(p,20000,levelView?z:1),ink::line.withAlpha(.6f));
    }
    if (mapping.frequencyStripe) {
        const float top=project(-1,20000,0).y;
        frequencyStripe(g,{x0-6,top,3,y1-top},20,20000,1);
    }
    for (float hz : {20.f,100.f,500.f,2000.f,10000.f,20000.f}) {
        auto front=project(-1,hz,0), back=project(-1,hz,1);
        line(levelView?front.withX(x0):back,levelView?back.withX(x1):project(1,hz,1),ink::line.withAlpha(.65f));
        if (perspective) {
            line(front,back,ink::line.withAlpha(.7f));
            line(project(1,hz,1),project(1,hz,0),ink::line.withAlpha(.55f));
        }
        ink::text(g, hz>=1000 ? juce::String(int(hz/1000))+"k" : juce::String(int(hz)),
                  {2,front.y-8,x0-12,16},12,mapping.frequencyStripe ? frequencyColour(hz) : ink::muted,juce::Justification::centredRight);
    }
    if (!levelView)
        for (float pan : {-1.f,1.f}) line(project(pan,20,0),project(pan,20000,0),ink::line);
    ink::text(g,"Hz",{10,5,40,20},11,ink::muted,juce::Justification::centredRight);
    for (int p : {-1,0,1}) {
        auto pt=project(float(p),20,levelView ? (p+1)*.5f : 0);
        auto label=levelView ? (p<0 ? "NEAR" : p>0 ? "FAR" : "DEPTH") : (p<0 ? "LEFT" : p>0 ? "RIGHT" : "CENTRE");
        ink::text(g,label,{pt.x-28,pt.y+8,56,18},11,ink::muted,juce::Justification::centred);
    }
    const float legendY=area.getBottom()-12;
    const juce::Colour shared{0xffe9b778};
    if (levelView) {
        const float exampleX=x0;
        const float exampleWidth=depthAxis.width(.5f);
        g.setColour(ink::mint); g.fillRect(Rect(exampleX,legendY-2,exampleWidth,4));
        auto reference=mapping.fixedReference ? juce::String(mapping.referenceDbfs,0)+" dBFS" : juce::String("loudest");
        auto caption=juce::String("Width   ")+juce::String(-mapping.dynamicRange/2,0)+" dB vs "+reference;
        ink::text(g,caption,{exampleX+exampleWidth+8,legendY-8,w-exampleWidth-94,16},11,ink::muted);
        g.setColour(shared); g.fillRect(Rect(x1-79,legendY-4,6,8));
        ink::text(g,"2+ parts",{x1-68,legendY-8,70,16},11,ink::muted);
        ink::text(g,"2+",{x1+2,y0-22,24,18},11,shared,juce::Justification::centred);
        g.setColour(ink::line.withAlpha(.55f)); g.fillRect(Rect(x1+10,y0,7,h));
    }
    if (perspective) {
        auto far=project(1,20,1);
        line(far,{x1+2,far.y},ink::line.withAlpha(.60f));
        ink::text(g,"FAR",{x1+4,far.y-8,25,16},10,ink::muted);
        ink::text(g,"NEAR",{x1+4,y1-8,26,16},10,ink::muted);
    } else if (plane) {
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
    if (!plane || mapping.energyLayer!=2)
        for (auto& o : frame.objects) order.push_back(&o);
    std::stable_sort(order.begin(),order.end(),[this](auto* a,auto* b){
        // Keep audible sources and their labels above dimmed neighbours.
        const bool dim=monitor.dimmed(a->id-1);
        if (dim!=monitor.dimmed(b->id-1)) return dim;
        return mappedDepth(*a)>mappedDepth(*b);
    });
    // A prism's front and back use the same camera transform as the floor.
    auto atDepth=[&](Point p,float from,float to) {
        const float scale=(1-mapping.perspective*to)/(1-mapping.perspective*from);
        return Point(cx+(p.x-cx)*scale, y1-fit*deck*to+(p.y-y1+fit*deck*from)*scale);
    };
    struct Glyph {
        const stage::Object* object;
        juce::Rectangle<float> bar;
        juce::Point<float> floorPoint;
        float depth, frontDepth, alpha;
        juce::Point<float> balance;
        float extentLeft,extentRight;
        PartNames::Match match;
    };
    std::vector<Glyph> glyphs;
    std::array<int,stage::frequencyBands> overlap{};
    for (auto* obj : order) {
        auto& o=*obj;
        const float depth=mappedDepth(o);
        const float z=perspective ? std::clamp(depth-.055f,0.f,.89f) : depth;
        const float scale=perspective ? 1-z*mapping.perspective : 1;
        float centre=mapping.peakCentre ? o.peakHz : o.centreHz;
        auto pt=partPoint(o.pan,centre,z);
        auto left=partPoint(std::clamp(o.pan+(o.left-o.pan)*mapping.width,-1.f,1.f),centre,z);
        auto right=partPoint(std::clamp(o.pan+(o.right-o.pan)*mapping.width,-1.f,1.f),centre,z);
        const auto reference=mapping.fixedReference ? std::optional<float>(mapping.referenceDbfs) : std::nullopt;
        // The block sits on the balance point. Stereo spread has a separate
        // whisker so a diffuse, left-leaning source cannot look centred.
        const float extent=std::max(0.f,right.x-left.x);
        const float bw=levelView ? depthAxis.width(stage::levelFraction(o,mapping.dynamicRange,reference))
                                 : std::clamp(extent*.32f,10.f*scale,72.f*scale);
        auto bounds=stage::spectralBounds(partPoint(o.pan,o.highHz,z).y,partPoint(o.pan,o.lowHz,z).y,
            pt.y,mapping.customHeight,mapping.height,mapping.minHeight*scale,mapping.maxHeight*scale);
        juce::Rectangle<float> bar(pt.x-bw*.5f,bounds.top,bw,bounds.bottom-bounds.top);
        const bool dim=monitor.dimmed(o.id-1);
        if (levelView && !o.releasing && !dim) {
            const float peak=*std::max_element(o.spectrum.begin(),o.spectrum.end());
            for (size_t i=0;i<overlap.size();++i)
                if (stage::bandVisible(o.spectrum[i],peak)) ++overlap[i];
        }
        float alpha=stage::opacity(o,mapping.opacityFloor,mapping.dynamicRange,mapping.opacityCurve,reference);
        if (dim) alpha*=.38f;
        else if (monitor.solos.contains(o.id-1)) alpha=std::max(alpha,.78f*o.presence);
        glyphs.push_back({obj,bar,project(0,20,depth).withX(atDepth(bar.getCentre(),z,depth).x),depth,z,
                          alpha,pt,left.x,right.x,labelFor(o)});
    }
    if (!stableStatus.isEmpty() && (!plane || mapping.energyLayer!=2))
        ink::text(g,stableStatus,{x0,y0,w,h},14,ink::paper,juce::Justification::centred);
    if (perspective && mapping.shadowStrength>0) {
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(floor);
        for (const auto& glyph : glyphs) {
            if (glyph.object->guide) continue;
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
                g.setColour((monitor.dimmed(selection-1) ? ink::muted : ink::colour(selection)).withAlpha(.68f*strength));
                g.drawEllipse(footprint,1.2f);
            }
        }
    }
    if (levelView) {
        for (int i=0;i<stage::frequencyBands;++i) if (overlap[i]>=2) {
            const float top=project(0,stage::bandEdgeHz(i+1),0).y;
            g.setColour(shared.withAlpha(overlap[i]==2 ? .76f : 1.f));
            g.fillRect(Rect(x1+10,top,7,project(0,stage::bandEdgeHz(i),0).y-top));
        }
    }
    if (!order.empty()) {
        const auto core=mapping.customHeight ? juce::String("Solid  custom height")
            : "Solid  "+juce::String(juce::roundToInt(coverage*100))+"% energy";
        const auto key=std::any_of(order.begin(),order.end(),[](auto* o){return o->guide;})
            ? core+"     Outline  saved position, no current match" : core+"     Bands  quieter energy"+(levelView ? "" : "     Whiskers  stereo extent");
        ink::text(g,key,{x0,4,w,19},11,ink::muted);
    }
    hits.clear();
    for (const auto& glyph : glyphs) {
        const auto& o=*glyph.object;
        const auto& bar=glyph.bar;
        const bool dim=monitor.dimmed(o.id-1);
        auto c=dim ? juce::Colour(0xffa2aab0) : ink::colour(o.id);
        if (selection==o.id) {
            if (perspective && mapping.shadowStrength>0) {
                const float dashes[]{3.f,4.f};
                g.setColour(c.withAlpha(.55f*o.presence*mapping.shadowStrength));
                g.drawDashedLine({{glyph.floorPoint.x,bar.getBottom()},glyph.floorPoint},dashes,2,1);
            }
            const auto bracket=bar.expanded(4,3);
            const auto edge=ink::paper.withAlpha(.65f*o.presence);
            for (const auto x : {bracket.getX(),bracket.getRight()})
                line({x,bracket.getCentreY()-3},{x,bracket.getCentreY()+3},edge);
        }
        if (o.guide) {
            const auto outline=bar.withSizeKeepingCentre(std::max(bar.getWidth(),12.f),std::max(bar.getHeight(),9.f));
            juce::Path hit;
            hit.addRoundedRectangle(outline,2.f);
            g.setColour(c.withAlpha(dim ? .35f : selection==o.id || monitor.solos.contains(o.id-1) ? .95f : .62f));
            g.strokePath(hit,juce::PathStrokeType(1.4f));
            hits.emplace_back(o.id,std::move(hit));
            continue;
        }
        if (!levelView && glyph.extentRight-glyph.extentLeft>bar.getWidth()+2) {
            const float y=std::clamp(glyph.balance.y,bar.getY(),bar.getBottom());
            const auto tint=c.withAlpha(.60f*glyph.alpha);
            line({glyph.extentLeft,y},{glyph.extentRight,y},tint);
            for (float x : {glyph.extentLeft,glyph.extentRight}) line({x,y-3},{x,y+3},tint);
        }
        juce::Path hit;
        // Show each supported band in its own position. Leave spectral gaps
        // empty outside the percentile core, even when its harmonics are far apart.
        const float peak=*std::max_element(o.spectrum.begin(),o.spectrum.end());
        const float fog=mapping.haze*std::sqrt(glyph.depth);
        for (int i=0;i<stage::frequencyBands;++i) {
            const float power=o.spectrum[i];
            if (!stage::bandVisible(power,peak)) continue;
            const float top=partPoint(o.pan,stage::bandEdgeHz(i+1),glyph.frontDepth).y;
            const float bottom=partPoint(o.pan,stage::bandEdgeHz(i),glyph.frontDepth).y;
            const float strength=std::clamp(1+std::log10(power/peak)/3,0.f,1.f);
            const float stripeWidth=std::max(5.f,bar.getWidth()*.80f);
            Rect stripe(bar.getCentreX()-stripeWidth/2,top+.5f,stripeWidth,std::max(1.f,bottom-top-1));
            g.setColour(c.interpolatedWith(ink::muted,.45f*fog).withAlpha(glyph.alpha*(.34f+.34f*strength)));
            g.fillRect(stripe);
            if (mapping.frequencyStripe && !dim) {
                g.setColour(frequencyColour(20.f*std::exp2(i/4.f)).withAlpha(glyph.alpha*.73f));
                g.fillRect(stripe.withWidth(2.f));
            }
            hit.addRectangle(stripe);
        }
        if (perspective) {
            const float z=glyph.frontDepth;
            const Rect back(atDepth(bar.getTopLeft(),z,z+.11f),atDepth(bar.getBottomRight(),z,z+.11f));
            paintPrism(g,bar,back,c,glyph.alpha,fog,hit);
        } else {
            paintBar(g,bar,c,glyph.alpha,glyph.depth,mapping.haze);
            hit.addRectangle(bar.expanded(3));
        }
        if (mapping.frequencyStripe && !dim)
            frequencyStripe(g,bar.withWidth(std::min(4.f,bar.getWidth()*.35f)),o.lowHz,o.highHz,
                            glyph.alpha);
        // A bright spine marks balance (or the depth coordinate) inside the span.
        const float x=glyph.balance.x;
        const float y=std::clamp(glyph.balance.y,bar.getY(),bar.getBottom());
        line({x,bar.getY()},{x,bar.getBottom()},ink::paper.withAlpha(.70f*glyph.alpha),1.3f);
        g.setColour(ink::paper.withAlpha(glyph.alpha));
        g.fillEllipse(x-2,y-2,4,4);
        hits.emplace_back(o.id,std::move(hit));
    }
    // Lay out short callouts after painting the bars so a nearer face cannot
    // cover their text. Prioritise the selected part, then the near ones.
    // Name the best visible match per candidate. Honour a pin, then prefer
    // audible tracks and keep an incumbent when two cue scores are close.
    std::vector<int> nextLabels(size_t(mapping.stableParts ? songParts.size() : parts.size()),0);
    labelTracks.resize(nextLabels.size());
    std::vector<float> bestScores(nextLabels.size(),0.f);
    for (const auto& glyph : glyphs) {
        const auto& o=*glyph.object;
        const int match=glyph.match.index;
        if (match<0) continue;
        float score=glyph.match.score*o.presence+(o.releasing ? 0.f : 1.f);
        if (labelTracks[size_t(match)]==o.id) score+=.09f;
        if (pinned && pinned->id==o.id) score+=3;
        if (glyph.match.confirmed) score+=6;
        if (score>bestScores[size_t(match)]) {
            bestScores[size_t(match)]=score;
            nextLabels[size_t(match)]=o.id;
        }
    }
    labelTracks=nextLabels;
    std::vector<Rect> tags;
    auto paintLabel=[&](const Glyph& glyph) {
        const auto& o=*glyph.object;
        if (mapping.labelMode==3 || (pinned && pinned->id==o.id)) return;
        const int match=glyph.match.index;
        juce::String name;
        if (mapping.labelMode==2) name="Part "+juce::String(o.id);
        else if (match>=0 && labelTracks[size_t(match)]==o.id) name=displayName(glyph.match);
        else if (match<0 && o.trebleSide) name=o.trebleSide<0 ? "L treble" : "R treble";
        else name="#"+juce::String(o.id);
        if (monitor.solos.contains(o.id-1)) name="S  "+name;
        if (monitor.mutes.contains(o.id-1)) name="M  "+name;
        const float tw=std::min(w,12.f+7.f*name.length());
        const float x=std::clamp(glyph.balance.x+9,x0,x1-tw);
        for (float shift : {0.f,-21.f,21.f,-42.f,42.f,-63.f,63.f}) {
            Rect box(x,std::clamp(glyph.bar.getY()-16+shift,y0,y1-17),tw,17);
            if (std::any_of(tags.begin(),tags.end(),[&](Rect r){return r.expanded(2).intersects(box);})) continue;
            const auto tint=monitor.dimmed(o.id-1) ? ink::muted : ink::colour(o.id);
            const float alpha=monitor.solos.contains(o.id-1) ? 1.f : o.guide ? .72f : .85f*o.presence;
            const auto anchor=Point(glyph.balance.x,std::clamp(glyph.balance.y,glyph.bar.getY(),glyph.bar.getBottom()));
            line(anchor,box.getConstrainedPoint(anchor),tint.withAlpha(.55f*alpha));
            g.setColour(ink::background.withAlpha(alpha)); g.fillRoundedRectangle(box,3);
            ink::text(g,name,box.reduced(4,0),12,tint.withAlpha(alpha),juce::Justification::centred,true);
            tags.push_back(box);
            juce::Path hit; hit.addRectangle(box); hits.emplace_back(o.id,std::move(hit));
            break;
        }
    };
    if (pinned && (!plane || mapping.energyLayer!=2)) {
        const float depth=mappedDepth(*pinned);
        const float z=perspective ? std::clamp(depth-.055f,0.f,.89f) : depth;
        auto anchor=partPoint(pinned->pan,mapping.peakCentre?pinned->peakHz:pinned->centreHz,z);
        const bool missing=std::none_of(order.begin(),order.end(),[&](auto* o){return o->id==pinned->id;});
        const bool held=missing || (pinned->releasing && pinned->presence<1);
        juce::String label="Part "+juce::String(pinned->id);
        const auto match=labelFor(*pinned);
        if (mapping.labelMode==1 && match.index>=0)
            label=displayName(match)+"  "+label;
        if (following.isNotEmpty()) label=following;
        if (mapping.stableParts && mapping.labelMode==1 && match.index>=0) label=songParts.label(match.index);
        if (monitor.solos.contains(pinned->id-1)) label="S  "+label;
        if (monitor.mutes.contains(pinned->id-1)) label="M  "+label;
        const auto status=mapping.stableParts ? songParts.status(pinned->id-1,songTime) : SongParts::Status::regular;
        if (status==SongParts::Status::assigned) label+="  assigned here";
        else if (status==SongParts::Status::outside) label+="  outside range";
        else if (pinned->guide) label+="  position";
        else if (held) label+=missing ? "  last seen" : "  fading";
        const float tagWidth=std::min(w,16+label.length()*7.f);
        auto tag=juce::Rectangle<float>(std::clamp(anchor.x+12,x0,x1-tagWidth),
                                       std::clamp(anchor.y-27,y0,y1-21),tagWidth,20);
        tags.push_back(tag);
        juce::Path hit; hit.addRectangle(tag); hits.emplace_back(pinned->id,std::move(hit));
        auto colour=held || monitor.dimmed(pinned->id-1) ? ink::muted : ink::colour(pinned->id);
        line(anchor,{std::clamp(anchor.x,tag.getX(),tag.getRight()),tag.getBottom()},colour);
        g.setColour(ink::background); g.fillRoundedRectangle(tag,3);
        g.setColour(colour); g.drawEllipse(anchor.x-3,anchor.y-3,6,6,1);
        ink::text(g,label,tag.reduced(4,0),12,colour,juce::Justification::centred);
    }
    for (auto it=glyphs.rbegin();it!=glyphs.rend();++it) if (it->object->id==selection) paintLabel(*it);
    for (auto it=glyphs.rbegin();it!=glyphs.rend();++it) if (it->object->id!=selection) paintLabel(*it);
    g.setColour(ink::line); g.drawRoundedRectangle(area.reduced(.5f),9,1);
}
void Stage::mouseDown(const juce::MouseEvent& e) {
    for (auto i=hits.rbegin(); i!=hits.rend(); ++i)
        if (i->second.contains(e.position)) {
            if (e.mods.isPopupMenu() && mapping.stableParts && onAssign) onAssign(i->first);
            else if (onSelect) onSelect(i->first);
            return;
        }
}
