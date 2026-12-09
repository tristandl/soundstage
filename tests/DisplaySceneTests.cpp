#include "DisplayScene.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
stage::Object source(int id, float hz, float pan, float db) {
    stage::Object o;
    o.id=id; o.peakHz=o.centreHz=hz; o.lowHz=.95f*hz; o.highHz=1.05f*hz;
    o.left=o.right=o.pan=pan; o.levelDb=-12+db; o.relativeDb=db;
    o.directPower=std::pow(10.f,o.levelDb/10.f); o.confidence=.85f;
    return o;
}
void sensitivity() {
    for (float sensitivity : {0.f,50.f,100.f}) {
        stage::SceneSettings settings; settings.sensitivity=sensitivity;
        stage::DisplayScene scene(settings);
        stage::Frame raw, out;
        for (int i=0;i<14;++i) raw.objects.push_back(source(i+1,100.f*(i+1),0,-1.f*i));
        for (int t=0;t<300;t+=15) {
            raw.sample=t; out=scene.advance(raw,1000);
            check(int(out.objects.size())<=settings.objectLimit(),"Bar cap exceeded");
        }
        check(int(out.objects.size())==settings.objectLimit(),"Sensitivity cap did not admit strongest sources");
        for (const auto& o : out.objects) check(o.id<=settings.objectLimit(),"Faint source displaced a stronger one");
    }
    stage::DisplayScene low({0,1,.32f}),high({100,1,.32f});
    stage::Frame f{0,{source(1,440,0,0),source(2,660,1,-23)}};
    for (int i=0;i<12;++i) { f.sample=i*15; low.advance(f,1000); high.advance(f,1000); }
    check(low.advance(f,1000).objects.size()==1 && high.advance(f,1000).objects.size()==2,
          "Sensitivity should filter weak energy even with free slots");
}
void persistenceAndMotion() {
    stage::DisplayScene scene;
    auto tone=source(10,440,-.6f,0);
    stage::Frame f{0,{tone}};
    for (int t=0;t<=150;t+=15) { f.sample=t; scene.advance(f,1000); }
    f.objects[0]=source(10,880,.6f,-12);
    f.objects[0].rmsDbfs=-28; f.objects[0].belowLoudestDb=-17;
    f.objects[0].reflectedPower=f.objects[0].directPower;
    f.sample=165;
    auto moved=scene.advance(f,1000).objects.at(0);
    check(moved.pan<-.50f && moved.centreHz<470 && moved.peakHz<470 && moved.left<-.5f
          && stage::depth(moved,{})<.15f,
          "A single hop jumped in pan, frequency, width or depth");
    check(moved.lowHz==f.objects[0].lowHz && moved.highHz==f.objects[0].highHz
          && moved.rmsDbfs==-28 && moved.belowLoudestDb==-17,"Bandwidth or loudness lagged behind a note");
    for (int t=180;t<=1155;t+=15) { f.sample=t; scene.advance(f,1000); }
    auto settled=scene.advance(f,1000).objects.at(0);
    check(settled.pan>.53f && settled.centreHz>845,"A sustained movement failed to settle within about one second");

    // A releasing DSP ID must not keep refreshing the presentation hold.
    f.objects[0].releasing=true;
    for (int t=1170;t<=1305;t+=15) { f.sample=t; scene.advance(f,1000); }
    f.objects.clear(); f.sample=1815;
    auto held=scene.advance(f,1000).objects.at(0);
    check(held.rmsDbfs<=-120 && held.belowLoudestDb<=-120,"Held bar retained an old loudness reading");
    check(held.id==10 && held.releasing && held.presence>0 && held.presence<1,"No fading hold across a dropout");
    f.sample=1830; f.objects={source(18,878,.58f,-8)};
    auto back=scene.advance(f,1000);
    check(back.objects.size()==1 && back.objects[0].id==10 && !back.objects[0].releasing,
          "A returning sound duplicated the held bar");
    f.objects.clear(); f.sample=2820;
    check(scene.advance(f,1000).objects.size()==1,"Hold expired early");
    f.sample=2835;
    check(scene.advance(f,1000).objects.empty(),"Stale bar after one-second hold");
    f.sample=45; f.objects={tone};
    check(scene.advance(f,1000).objects.empty(),"Seek inherited future state");
}
void resistChurn() {
    stage::DisplayScene scene({0,1,.32f});
    stage::Frame f{0,{source(1,220,-.5f,-8),source(2,880,.5f,-9)}};
    for (int t=0;t<=240;t+=15) { f.sample=t; scene.advance(f,1000); }
    f.objects.push_back(source(3,1500,0,0));
    for (int t=255;t<=1005;t+=15) {
        f.sample=t;
        auto out=scene.advance(f,1000);
        check(out.objects.size()==2 && out.objects[0].id==1 && out.objects[1].id==2,"Incumbents swapped prematurely");
    }
    for (int t=1020;t<=1350;t+=15) { f.sample=t; scene.advance(f,1000); }
    const auto out=scene.advance(f,1000);
    check(std::any_of(out.objects.begin(),out.objects.end(),[](auto& o){return o.id==3;}),"Strong sustained challenger stayed hidden");
}
}
int main() {
    try { sensitivity(); persistenceAndMotion(); resistChurn(); }
    catch (const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}
