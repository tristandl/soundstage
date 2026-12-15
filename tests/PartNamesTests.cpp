#include "../src/app/StableParts.h"
#include "../src/app/PassageTime.h"
#include "../src/core/DisplayScene.h"
#include <iostream>
#include <numbers>
#include <cmath>
#include <stdexcept>

namespace {
void check(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }

void wholeSongSearch(bool mirror) {
    // Start with a louder centred bass and a constant tone on the opposite
    // side. The repeating high texture enters only in the second half.
    constexpr double rate=48000;
    stage::Analyser analyser(rate,{});
    const int hop=analyser.hop();
    stage::SongSurvey scan(hop/rate);
    std::vector<float> left(hop),right(hop);
    for (int start=0;start<int(8*rate);start+=hop) {
        for (int j=0;j<hop;++j) {
            const int n=start+j;
            const double phase=2*std::numbers::pi*n/rate;
            float shaker=0;
            if (n>=4*rate) {
                for(int k=0;k<24;++k)
                    shaker+=.001f*std::sin(phase*(5200+153*k)+.53*k*k);
                shaker*=.12f+.88f*std::exp(-float(n%6000)/1392.f);
            }
            const float bass=.20f*std::sin(phase*93.75);
            const float steady=.03f*std::sin(phase*11250);
            left[j]=bass+shaker+.1f*steady; right[j]=bass+.22f*shaker+steady;
            if (mirror) std::swap(left[j],right[j]);
        }
        if (auto frame=analyser.push(left.data(),right.data());frame && frame->energySample>=0) scan.observe(*frame);
    }
    auto index=std::make_shared<stage::SongIndex>(scan.finish());
    PartNames p;
    p.edit("Bass guitar, Maracas, Low sabar, Track Z");
    p.useSong(index);
    const auto* shaker=p.passage(1);
    check(shaker && shaker->sample>=4*rate && shaker->hz>3500 && shaker->pan*(mirror?1.f:-1.f)>.25f,
          "Untaught shaker should point to the later passage in the correct ear");
    auto recurrence=shaker->passage; recurrence.id=6789;
    check(p.match(recurrence,shaker->sample).index==1 && !p.match(recurrence,shaker->sample).confirmed,
          "The passage must map back to a box across a fresh tracking pass");
    check(p.passage(0) && !p.passage(3),"The scan should recognise bass and leave an arbitrary name open");
    // The display consumes timestamped raw observations; the tracker is free to
    // renumber, split or lose the source without moving the instrument's box.
    SongParts layout(p);
    StableParts stable;
    std::deque<stage::Frame> history;
    const auto start=shaker->sample;
    const auto tick=[&](std::int64_t t,const std::vector<stage::Object>& observations,int limit=6) {
        history.push_back({t,observations});
        auto boxes=stable.boxes(layout,history,t,rate,1.0f,limit,1);
        auto found=std::find_if(boxes.begin(),boxes.end(),[](const auto& o){return o.id==2;});
        check(found!=boxes.end() && int(boxes.size())<=limit,"The shaker lost its reserved slot");
        check(std::count_if(boxes.begin(),boxes.end(),[](const auto& o){return o.id==2;})==1,
              "Multiple simultaneous matches duplicated the shaker");
        check(found->pan==shaker->passage.pan && found->lowHz==shaker->passage.lowHz &&
              found->highHz==shaker->passage.highHz && found->centreHz==shaker->passage.centreHz &&
              stage::depth(*found,{})==stage::depth(shaker->passage,{}),"A hit moved the stable geometry");
        return *found;
    };
    history.push_back({start-480,{}});
    check(stable.boxes(layout,history,start-480,rate,1.f,6,-1).empty(),"An unseen source occupied the stage");
    auto hit=shaker->passage; hit.rmsDbfs=-24; hit.belowLoudestDb=-6;
    auto weak=hit; weak.id+=18; weak.rmsDbfs=-47; weak.belowLoudestDb=-29; weak.pan*=.97f;
    const auto active=tick(start,{weak,hit});
    check(!active.releasing && active.rmsDbfs==-24,"Duplicate measurements must use the strongest level");
    auto elsewhere=hit; elsewhere.pan=-hit.pan; elsewhere.rmsDbfs=-8;
    const auto gap=tick(start+6000,{elsewhere},1);
    check(gap.releasing && gap.rmsDbfs==-120 && gap.displayMeter->absoluteDb<active.displayMeter->absoluteDb,
          "A gap between hits should release the meter without claiming a current measurement");
    auto paused=stable.boxes(layout,history,start+6000,rate,1.f,1,1);
    check(paused.front().displayMeter->absoluteDb==gap.displayMeter->absoluteDb,"A paused clock changed the meter");
    history.push_back({start+60000,{}});
    check(stable.boxes(layout,history,start+60000,rate,1.f,1,-1).empty(),"A held part should leave after a full gap");
    const auto guide=stable.boxes(layout,history,start+60000,rate,1.f,1,1);
    check(guide.size()==1 && guide[0].guide && guide[0].rmsDbfs==-120 && stable.meters()[1]==0,
          "A pinned sound must remain locatable without claiming a measurement");
    const auto replay=stable.boxes(layout,history,start,rate,1.f,1,1);
    check(replay.front().id==2 && replay.front().rmsDbfs==-24,"Seeking back failed to restore the original state");
    stable.reset(); history.clear(); hit.id+=456;
    check(!tick(start,{hit}).releasing,"Replaying a renumbered hit failed to reactivate its original position");
    p.edit("Shaker, Cabasa");
    check(!p.passage(0) && !p.passage(1),"Acoustically identical names must stay ambiguous");
    p.edit("Cabasa");
    check(p.passage(0) && p.song()==index,"Editing the list should reuse the scan and resolve new names");
    p.useSong({}); check(!p.passage(0),"Switching files left a stale result");
    p.useSong(std::make_shared<stage::SongIndex>());
    check(!p.passage(0),"Silence should have no passage");
}
stage::Object tone(int band,float pan) {
    stage::Object o;
    o.id=band;
    o.centreHz=o.peakHz=20*std::exp2(band*.25f);
    o.lowHz=o.centreHz*.93f; o.highHz=o.centreHz*1.07f;
    o.left=o.pan=o.right=pan;
    o.spectrum[size_t(band)]=.001f;
    o.rmsDbfs=-30; o.belowLoudestDb=-5; o.coherence=1; o.confidence=.9f;
    o.directPower=.001f; o.peakShare=1;
    return o;
}
void discoveryAndActivity() {
    std::vector<stage::Object> sounds;
    for (float pan:{-.65f,.65f}) for (int band:{6,11,16,21,26,31})
        sounds.push_back(tone(band,pan));
    stage::SongSurvey scan(.015);
    for (int i=0;i<160;++i) scan.observe({i*15,sounds,i*15});
    PartNames parts; parts.edit("Unknown part");
    auto index=std::make_shared<stage::SongIndex>(scan.finish());
    parts.useSong(index);
    check(parts.foundCount()==12 && parts.size()==13 && !parts.passage(0),
          "The vocabulary or a ten-part cap hid independent sounds");
    check(parts.names().size()==1 && parts.save().getArray()->size()==1,
          "File-specific discoveries became part of a saved search list");
    for (int i=1;i<parts.size();++i) {
        const auto& r=*parts.passage(i);
        check(parts.measuredMatch(r.passage,r.sample).index==i,"Discovered sound cannot be selected at its passage");
    }
    stage::SceneSettings settings;
    check(settings.partLimit(parts.foundCount())==10,"Expected ten slots by default");
    settings.sensitivity=100;
    SongParts layout(parts);
    StableParts stable;
    std::deque<stage::Frame> history{{0,sounds}};
    auto boxes=stable.boxes(layout,history,0,1000,1,settings.partLimit(parts.foundCount()),-1);
    check(boxes.size()==12,"High sensitivity should show all independent sources");
    auto stronger=sounds.back(); stronger.rmsDbfs=-18; stronger.belowLoudestDb=0;
    history.push_back({100,{stronger}});
    auto scarce=stable.boxes(layout,history,100,1000,1,1,-1);
    check(scarce.size()==1 && scarce[0].rmsDbfs==-18,"A quiet earlier list entry took the active part's slot");
    check(std::count_if(stable.meters().begin(),stable.meters().end(),[](float x){return x>0;})==12,
          "Lowering sensitivity hid parts from the list meters");
    auto before=scarce.front();
    stronger.pan-=.1f;
    history.push_back({115,{stronger}});
    auto after=stable.boxes(layout,history,115,1000,1,1,-1).front();
    check(after.id==before.id && after.pan<before.pan && after.pan>stronger.pan,
          "The displayed part should move gently toward a changed balance");
    auto all=stable.boxes(layout,history,2500,1000,1,1,-1,.32f,.8f,true);
    check(all.size()==12 && std::all_of(all.begin(),all.end(),[](auto& box){return box.guide;}),
          "Show all must display every reference even with a low cap and no live matches");
    PartMonitor monitoring;
    monitoring.toggle(1,false); monitoring.toggle(2,false); monitoring.toggle(3,true);
    auto locators=stable.boxes(layout,history,2500,1000,1,1,-1,.32f,.8f,false,monitoring);
    check(locators.size()==3 && std::all_of(locators.begin(),locators.end(),[](auto& box){return box.guide;}),
          "All solos and mutes should stay visible in tracking gaps");
    parts.useSong({});
    check(parts.size()==1 && parts.foundCount()==0,"Discovered sounds leaked into the next song");
}

void sharedLowRegister() {
    auto bass=tone(8,0);
    bass.instrumentScores[size_t(stage::Instrument::bass)]=.68f;
    bass.instrumentScores[size_t(stage::Instrument::kick)]=.35f;
    auto attack=bass;
    attack.instrumentScores[size_t(stage::Instrument::kick)]=.95f;
    attack.rmsDbfs=-15;
    stage::SongSurvey scan(.015);
    for (int i=0;i<300;++i) scan.observe({i*15,{i%30<5 ? attack : bass},i*15});
    PartNames parts; parts.edit("Kick, Bass");
    parts.useSong(std::make_shared<stage::SongIndex>(scan.finish()));
    check(parts.measuredMatch(attack,0).index==0 && parts.measuredMatch(bass,225).index==1,
          "A short attack inherited the preceding bass note's identity");
}
void lowRegisterRecovery() {
    auto index=std::make_shared<stage::SongIndex>();
    auto& r=index->regions.emplace_back();
    r.key=480; r.passage=tone(8,0); r.hz=r.passage.centreHz;
    r.shape=stage::spectralShape(r.passage);
    r.texture=stage::Texture::bassNote;
    PartNames p; p.edit("Unknown"); p.useSong(index);
    SongParts map(p);
    check(map.count()==0,"Weak scan region should be optional");
    const int bass=map.addRegion(0);
    check(bass>=0 && map.count()==1 && map.target(bass).masks.size()==1 && map.addRegion(0)<0,
          "Adding an unmatched bass region failed or created a duplicate");
    check(map.undo() && map.count()==0 && map.redo() && map.count()==1,"Undoing recovery failed");
    map.rename(bass,"Bass");
    p.edit("Kick, Snare, Shekere"); map.sync();
    check(map.name(bass)=="Bass" && map.count()==1,"Changing the search erased a manually recovered bass");
    PartNames again; again.useSong(index);
    SongParts saved(again);
    check(saved.restore(map.save()) && saved.count()==1 && saved.name(bass)=="Bass","Recovery did not survive reloading");
}
void intermittentHorns() {
    auto horn=tone(24,-.34f); horn.fundamentalHz=320; horn.highHz=2600; horn.lowHz=320;
    horn.spectrum[16]=.0004f; horn.spectrum[20]=.0006f;
    auto nearby=horn; nearby.fundamentalHz=0;
    std::deque<stage::Frame> history;
    stage::SongSurvey scan(.015);
    for (int i=0;i<350;++i) {
        const bool phrase=(i>=80 && i<150) || (i>=275 && i<340);
        history.push_back({i*15,{phrase || i==20 ? horn : nearby},i*15});
        scan.observe(history.back());
    }
    PartNames parts; parts.edit("Brass");
    parts.useSong(std::make_shared<stage::SongIndex>(scan.finish()));
    check(parts.passage(0),"Resolved bright partials did not suggest a horn passage");
    SongParts layout(parts);
    StableParts stable;
    const auto shown=[&](int hop) {
        const auto boxes=stable.boxes(layout,history,hop*15,1000,.5f,10,0);
        return std::any_of(boxes.begin(),boxes.end(),[](const auto& o){return o.id==1 && !o.guide;});
    };
    check(!shown(20) && !shown(70) && shown(100) && !shown(230) && shown(300),
          "A one-frame coincidence or unrelated sound kept the horns on stage between phrases");
}
void editSongParts() {
    check(passage::parseTime("0:07.250")==7.25 && passage::parseTime("65.25")==65.25 &&
          passage::stamp(59.9999)=="1:00.000" && passage::parseTime("1:60")<0 &&
          passage::parseTime("2..8")<0 && passage::parseTime("")<0,
          "Passage times should accept seconds or minutes and seconds");
    auto a=tone(16,-.4f),b=tone(28,.55f);
    a.bins=std::make_shared<stage::Contributions>(stage::Contributions{{292,-.61f,.0005f},{343,-.19f,.0005f}});
    b.bins=std::make_shared<stage::Contributions>(stage::Contributions{{2560,.55f,.001f}});
    stage::SongSurvey survey(.015);
    for (int i=0;i<220;++i) survey.observe({i*15,{a,b},i*15});
    PartNames raw; raw.edit("Unknown");
    raw.useSong(std::make_shared<stage::SongIndex>(survey.finish()));
    SongParts map(raw);
    check(map.count()==2,"Expected two selectable discoveries");
    int left=map.passage(1)->pan<0 ? 1 : 2,right=3-left;
    check(map.rename(left,"Congas") && map.label(left)=="Congas" && map.duplicate(right," congas ")==left,
          "Custom labels must stay distinct from search terms");
    check(raw.names().size()==1 && raw.names()[0]=="Unknown","A correction changed the analyser's search list");
    check(map.hide(left,true) && map.count()==1 && map.target(left).masks.empty(),"Hidden part is still audible");
    check(map.undo() && map.visible(left) && map.redo() && !map.visible(left),"Undo or redo failed");
    check(map.hide(left,false) && !map.canRedo(),"Restoring a sound failed");
    check(!map.cuts(right,SongParts::Axis::frequency) && map.split(right,SongParts::Axis::frequency,123)<0,
          "A one-bin example produced an empty child");
    auto timing=std::make_shared<stage::TimingSplit>();
    timing->step=.5; timing->example={.5,1.5}; timing->balance={255,255,0,0};
    timing->a[62]=1; timing->b[66]=1;
    {
        SongParts local=map;
        SongParts::Measurements now(size_t(raw.size()),nullptr);
        now[size_t(local.source(left))]=&a;
        now[size_t(local.source(right))]=&b;
        check(local.assign(left,right,{0,3},3)<0 && local.assign(left,right,{2,1},3)<0 &&
              local.assign(left,left,{0,1},3)<0 && local.assign(left,right,{0,4},3)<0,
              "Invalid assignment or whole-song merge accepted as a passage");
        check(local.assign(left,right,{.5,1.5},3)==right && local.count()==2 &&
              local.name(left)=="Congas" && local.name(right)==map.name(right),
              "A local correction changed whole-song identities");
        check(local.measure(left,now,.8,.49) && !local.measure(left,now,.8,.5) &&
              !local.measure(left,now,.8,1.49) && local.measure(left,now,.8,1.5) &&
              local.measure(right,now,.8,1)->lowHz==292 && local.measure(right,now,.8,1.5)->lowHz==b.lowHz,
              "A passage did not move both edges of the selected spectrum");
        check(local.target(left).masks.size()==2 && local.target(right).masks.back().span==SongParts::Span{.5,1.5}
              && local.assign(left,right,{.6,1.4},3)<0,"A second move duplicated audio");
        StableParts stage;
        std::deque<stage::Frame> frames{{450,{a,b},450},{550,{a,b},550},{1450,{a,b},1450},{1500,{a,b},1500}};
        auto boxes=[&](int t){return stage.boxes(local,frames,t,1000,2,8,-1);};
        check(boxes(450).size()==2,"A local edit changed the earlier stage");
        const auto boundary=boxes(500);
        check(boundary.size()==1 && boundary.front().guide && boundary.front().id==right+1,
              "Hold crossed the start of an edit or a passage guide was missing");
        const auto inside=boxes(1450);
        check(inside.size()==1 && inside.front().id==right+1 && std::abs(inside.front().lowHz-292)<.001f,
              "Two boxes survived during an assigned passage");
        auto later=boxes(1500);
        check(later.size()==2 && std::find_if(later.begin(),later.end(),[&](auto& o) {
            return o.id==right+1 && o.lowHz==b.lowHz;
        })!=later.end(),"The new spectrum lingered after the edit");
        SongParts loaded(raw);
        check(loaded.restore(juce::JSON::parse(juce::JSON::toString(local.save()))) &&
              loaded.status(right,1)==SongParts::Status::assigned &&
              loaded.status(left,1)==SongParts::Status::outside && loaded.status(right,2)==SongParts::Status::regular &&
              !loaded.measure(left,now,.8,1) && loaded.measure(left,now,.8,2) &&
              loaded.undo() && loaded.measure(left,now,.8,1) && loaded.redo() && !loaded.measure(left,now,.8,1),
              "Passage or undo history lost on reload");
        check(!loaded.restore(juce::JSON::parse(R"([[["",false,[[1,0,20001,-1,2,[1,0,true]]]]]])")) &&
              !loaded.measure(left,now,.8,1),"Invalid time metadata damaged the layout");
        check(loaded.merge(left,right) && loaded.target(right).masks.size()==2 &&
              loaded.pieces(right).back().span==SongParts::Span{},"Merging a local correction did not reunite the pieces");
        check(local.assign(left,right,{0,.5},3)==right && local.target(right).masks.size()==2 &&
              local.target(right).masks.back().span==SongParts::Span{0,1.5} && local.exampleTime(left,1000)>=1.5,
              "Adjacent assignments should join and update the source jump time");
        const int tail=local.assign(left,-1,{2.5,3},3,"Tail");
        check(tail>=0 && local.count()==3 && local.name(tail)=="Tail" && local.exampleTime(tail,1000)>=2.5 &&
              local.measure(tail,now,.8,2.7) && !local.measure(tail,now,.8,2.4) &&
              local.merge(tail,left) && local.target(left).masks.size()==1,
              "Creating or rejoining a passage-only part failed");
        SongParts cut=map;
        const auto upper=cut.split(left,SongParts::Axis::frequency,320);
        check(cut.assign(upper,right,{0,1},3)==right && cut.target(right).masks.back().bounds.low==320 &&
              cut.measure(left,now,.8,.5)->highHz==292 && cut.measure(right,now,.8,.5)->lowHz==343 &&
              cut.measure(upper,now,.8,2)->lowHz==343,"A passage discarded an earlier frequency cut");
    }
    const auto initial=juce::JSON::toString(map.save());
    auto trialTiming=map.previewTiming(left,timing);
    check(trialTiming[0].masks.front().timing.model==timing && trialTiming[1].masks.front().timing.second &&
          juce::JSON::toString(map.save())==initial,"Timing audition changed saved edits");
    const int timed=map.splitByTiming(left,timing);
    check(timed>=0 && !map.canSplitByTiming(timed) && map.exampleTime(timed,1000)==1.5,
          "Timing children did not have separate listening points");
    SongParts::Measurements live(size_t(raw.size()),nullptr);
    live[size_t(map.source(left))]=&a;
    check(map.measure(left,live,.8,.5) && !map.measure(timed,live,.8,.5) &&
          !map.measure(left,live,.8,1.5) && map.measure(timed,live,.8,1.5),
          "Timing activity did not reach the stage");
    SongParts timedCopy(raw);
    check(timedCopy.restore(juce::JSON::parse(juce::JSON::toString(map.save()))) &&
          timedCopy.target(left).masks.front().timing.model->balance==timing->balance &&
          timedCopy.target(timed).masks.front().timing.second,"Saved timing model missing or reversed");
    check(timedCopy.assign(timed,right,{1,2},3)==right &&
          timedCopy.restore(juce::JSON::parse(juce::JSON::toString(timedCopy.save()))) &&
          timedCopy.target(right).masks.back().timing.second &&
          timedCopy.target(right).masks.back().span==SongParts::Span{1,2} && timedCopy.undo(),
          "Passage metadata lost one side of a timing split");
    check(timedCopy.merge(timed,left) && timedCopy.canSplitByTiming(left) && timedCopy.target(left).masks.size()==1 &&
          timedCopy.undo() && timedCopy.visible(timed) && timedCopy.redo() && !timedCopy.visible(timed),
          "Rejoining a timing split lost its original profile or history");
    check(map.undo() && map.count()==2,"Timing split should be one undo step");
    const auto original=juce::JSON::toString(map.save());
    const auto trial=map.previewSplit(left,SongParts::Axis::frequency,320);
    check(juce::JSON::toString(map.save())==original && map.count()==2,"Listening changed the layout or undo history");
    const int second=map.split(left,SongParts::Axis::frequency,320);
    check(trial[0].masks.front().bounds==map.target(left).masks.front().bounds &&
          trial[1].masks.front().bounds==map.target(second).masks.front().bounds,
          "Applied split sounds different from preview");
    check(second>=0 && map.count()==3 && map.target(second).masks[0].bounds.low==320,
          "Frequency edit did not reach the solo mask");
    auto lo=map.example(left),hi=map.example(second);
    check(lo && hi && lo->highHz==292 && hi->lowHz==343 && lo->pan<hi->pan &&
          std::abs(lo->rmsDbfs-(-33.01f))<.02f,"Split ignored the measured energy or stereo position");
    std::deque<stage::Frame> frames{{0,{a,b}}};
    StableParts stable;
    auto boxes=stable.boxes(map,frames,0,1000,1,6,-1);
    check(boxes.size()==3,"Both sides of a simultaneous split should appear");
    auto restored=map.save();
    SongParts copy(raw);
    check(copy.restore(juce::JSON::parse(juce::JSON::toString(restored))) && copy.count()==3 &&
          copy.name(second)==map.name(second) && copy.example(second)->pan==hi->pan,
          "Saved corrections did not survive a fresh session");
    check(copy.undo() && copy.name(left)=="Congas" && copy.count()==2,
          "The original identity disappeared when undoing a saved split");
    int r=copy.split(left,SongParts::Axis::pan,-.4f);
    check(r>=0 && copy.example(r)->pan>-.4f && copy.example(left)->pan<-.4f,"Stereo split ignored bin balance");
    check(copy.merge(r,left) && std::abs(copy.example(left)->rmsDbfs+30)<.01f,
          "Merging the split doubled or lost spectral power");
    PartMonitor monitor;
    monitor.toggle(left,false); monitor.toggle(right,false);
    check(!monitor.dimmed(left) && !monitor.dimmed(right) && monitor.dimmed(42),
          "Solo should grey every row outside the group");
    auto combined=copy.target(monitor.solos);
    check(combined.masks.size()==2,"Selecting a second part discarded the previous solo");
    monitor.toggle(left,true); monitor.toggle(right,true);
    check(monitor.dimmed(left) && monitor.dimmed(right) && !monitor.dimmed(42),"Mute greyed the wrong rows");
    check(monitor.solos.empty() && monitor.mutes.size()==2,"Mutes did not replace solos on the same rows");
    monitor.toggle(left,false);
    check(monitor.solos.contains(left) && monitor.mutes.contains(right),"Solo dropped another mute");
    monitor.merged(left,right);
    check(monitor.solos.contains(right) && monitor.solos.size()==1 && monitor.mutes.empty(),
          "Monitor selection failed to follow a merge");
    check(copy.merge(left,right,"Percussion") && copy.count()==1 && copy.label(right)=="Percussion" &&
          copy.target(right).masks.size()==2,"Merged sources lost a mask or a label");
    auto merged=copy.target(monitor.solos);
    check(merged.masks.size()==combined.masks.size() && merged.gainDb==combined.gainDb &&
          merged.masks[0].shape==combined.masks[1].shape && merged.masks[1].pan==combined.masks[0].pan,
          "A merged solo did not preserve both original profiles");
    const auto trialMerge=copy.previewSplit(right,SongParts::Axis::pan,0);
    const auto child=copy.split(right,SongParts::Axis::pan,0);
    check(child>=0 && trialMerge[0].masks.size()==2 && trialMerge[1].masks.size()==2 &&
          trialMerge[0].masks[1].bounds==copy.target(right).masks[1].bounds &&
          trialMerge[1].masks[0].bounds==copy.target(child).masks[0].bounds && copy.undo(),
          "A stereo preview lost one of the merged sources or created extra undo steps");
    int recovered=copy.recover(map.source(left));
    check(recovered>=0 && copy.count()==2 && copy.name(right)=="Percussion" && copy.target(right).masks.size()==1 &&
          copy.target(recovered).masks.size()==1 && copy.undo() && copy.count()==1,
          "Recover should pull one detection out of a merge without discarding other edits");
    SongParts splitCopy(raw);
    check(splitCopy.restore(map.save()),"Could not prepare a split layout");
    int full=splitCopy.recover(map.source(left));
    check(full>=0 && splitCopy.count()==2 && splitCopy.target(full).masks.front().bounds==SongParts::Bounds{},
          "Recovery did not reassemble the original after a split");
    stable.reset();
    boxes=stable.boxes(copy,frames,0,1000,1,6,-1);
    check(boxes.size()==1 && boxes.front().lowHz==292 && boxes.front().highHz==2560 &&
          std::abs(boxes.front().rmsDbfs+26.99f)<.02f,"The merged box should contain both spectra once");
    frames.push_back({1500,{a}});
    boxes=stable.boxes(copy,frames,1500,1000,1,6,-1);
    check(boxes.size()==1 && boxes.front().id==right+1 && boxes.front().highHz<400,
          "The merged identity did not follow its surviving component");
    raw.edit("Unknown, Unknown two"); copy.sync();
    check(copy.count()==1 && copy.name(right)=="Percussion","A change in search order reassigned a correction");
    check(!copy.restore(juce::JSON::parse("[42]")) && copy.name(right)=="Percussion","Invalid metadata damaged the layout");
}
void namesAndExamples() {
    PartNames parts;
    check(parts.nameCount()==7 && parts.names().contains("Horns"),"Horns missing from the initial search");
    parts.edit("Kick, Snare, shaker, BASS\r\nSabar\nBongo\nOrgan\nLead vocal\n  Bell A  \nBell B\nbell a\n");
    check(parts.size()==10 && parts.name(8)=="Bell A","Paste, trimming or duplicate handling failed");
    stage::Object o; o.id=34; o.spectrum[20]=.012f; o.spectrum[21]=.008f; o.pan=-.4f;
    o.instrumentScores[size_t(stage::Instrument::handDrum)]=.94f;
    check(parts.match(o).index==-1,"Indistinguishable untrained drum names received an arbitrary guess");
    o.instrumentScores={};
    parts.assign("Bell A",o,true);
    check(parts.match(o).confirmed && parts.name(parts.match(o).index)=="Bell A","Manual exact name was lost");
    auto returning=o; returning.id=66;
    for (auto& power:returning.spectrum) power*=.06f;
    auto guess=parts.match(returning);
    check(!guess.confirmed && guess.index==8,"The example did not recognise a quieter recurrence");
    auto other=returning; other.id=77; other.spectrum={}; other.spectrum[32]=1;
    check(parts.match(other).index==-1,"Unrelated register inherited a custom name");
    parts.assign(juce::String::fromUTF8("Agogô"),other,true);
    check(parts.size()==11 && parts.name(parts.match(other).index)==juce::String::fromUTF8("Agogô"),"New typed name was lost");
    parts.edit(juce::String::fromUTF8("Agogô, bell A, Bell B, shaker"));
    check(parts.match(returning).index==1,"Editing the list lost a retained example");

    auto json=juce::JSON::parse(juce::JSON::toString(parts.save()));
    PartNames loaded;
    check(loaded.restore(json,{}) && loaded.names()==parts.names(),"Custom list failed to round-trip");
    check(loaded.match(o).index==1 && !loaded.match(o).confirmed,"Preset persisted transient track IDs or lost examples");
    check(loaded.match(other).index==0,"Second saved example failed to round-trip");
    loaded.assign("Bell B",o,true);
    loaded.clearTrackIds();
    check(!loaded.match(o).confirmed,"Reused IDs must not inherit confirmed labels");
    check(loaded.match(o).index<0,"Indistinguishable examples received an arbitrary label");

    check(loaded.restore({},(1<<0)|(1<<5)) && loaded.names().joinIntoString(",")=="Kick,Organ","Legacy mask migration failed");
    loaded.edit(""); check(loaded.size()==0,"Empty list was replaced by defaults");
    check(loaded.restore(juce::JSON::parse("[]"),{}) && loaded.size()==0,"Empty list preset failed");
    check(!loaded.restore(juce::JSON::parse(R"([{"name":"Broken","shape":[0]}])"),{}) && loaded.size()==0,
          "Invalid example partially replaced the list");
}
}
int main() {
    try { namesAndExamples(); wholeSongSearch(false); wholeSongSearch(true); discoveryAndActivity(); sharedLowRegister(); lowRegisterRecovery(); intermittentHorns(); editSongParts(); }
    catch (const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
    return 0;
}
