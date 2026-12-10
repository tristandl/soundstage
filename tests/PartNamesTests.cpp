#include "../src/app/StableParts.h"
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
    StableParts stable;
    std::deque<stage::Frame> history;
    const auto start=shaker->sample;
    const auto tick=[&](std::int64_t t,const std::vector<stage::Object>& observations,int limit=6) {
        history.push_back({t,observations});
        auto boxes=stable.boxes(p,history,t,rate,1.0f,limit,1);
        auto found=std::find_if(boxes.begin(),boxes.end(),[](const auto& o){return o.id==2;});
        check(found!=boxes.end() && int(boxes.size())<=limit,"The shaker lost its reserved slot");
        check(std::count_if(boxes.begin(),boxes.end(),[](const auto& o){return o.id==2;})==1,
              "Multiple simultaneous matches duplicated the shaker");
        check(found->pan==shaker->passage.pan && found->lowHz==shaker->passage.lowHz &&
              found->highHz==shaker->passage.highHz && found->centreHz==shaker->passage.centreHz &&
              stage::depth(*found,{})==stage::depth(shaker->passage,{}),"A hit moved the stable geometry");
        return *found;
    };
    check(tick(start-480,{}).releasing,"An unseen source must start as a quiet outline");
    auto hit=shaker->passage; hit.rmsDbfs=-24; hit.belowLoudestDb=-6;
    auto weak=hit; weak.id+=18; weak.rmsDbfs=-47; weak.belowLoudestDb=-29; weak.pan*=.97f;
    const auto active=tick(start,{weak,hit});
    check(!active.releasing && active.rmsDbfs==-24,"Duplicate measurements must use the strongest level");
    auto elsewhere=hit; elsewhere.pan=-hit.pan; elsewhere.rmsDbfs=-8;
    const auto gap=tick(start+6000,{elsewhere},1);
    check(!gap.releasing && gap.rmsDbfs==-120 && gap.displayMeter->absoluteDb<active.displayMeter->absoluteDb,
          "A gap between hits should release the meter without claiming a current measurement");
    auto paused=stable.boxes(p,history,start+6000,rate,1.f,1,1);
    check(paused.front().displayMeter->absoluteDb==gap.displayMeter->absoluteDb,"A paused clock changed the meter");
    check(tick(start+60000,{}).releasing,"A long dropout should leave an outline in place");
    const auto replay=stable.boxes(p,history,start,rate,1.f,1,1);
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
void namesAndExamples() {
    PartNames parts;
    check(parts.size()==6,"Built-in defaults changed");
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
    try { namesAndExamples(); wholeSongSearch(false); wholeSongSearch(true); }
    catch (const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
    return 0;
}
