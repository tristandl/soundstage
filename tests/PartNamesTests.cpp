#include "../src/app/PartNames.h"
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }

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
    try { namesAndExamples(); }
    catch (const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
    return 0;
}
