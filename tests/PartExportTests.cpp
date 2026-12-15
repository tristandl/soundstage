#include "../src/app/PartExport.h"
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace juce;
namespace {
void check(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void test(int length) {
    using Filter=PartExport::Filter;
    constexpr int rate=44100;
    TemporaryFile temp;
    const auto dir=temp.getFile();
    check(dir.createDirectory().wasOk(),"Temporary folder");
    const auto input=dir.getChildFile("song.wav");
    WavAudioFormat format;
    AudioBuffer<float> original(2,length);
    for (int i=0;i<length;++i) {
        original.setSample(0,i,float(.24*std::sin(2*std::numbers::pi*i*2600/rate)));
        original.setSample(1,i,float(.17*std::cos(2*std::numbers::pi*i*300/rate)));
    }
    original.setSample(0,0,.89f);
    original.setSample(1,length-1,-.67f);
    {
        std::unique_ptr<AudioFormatWriter> writer(format.createWriterFor(input.createOutputStream().release(),rate,2,32,{},0));
        check(writer && writer->writeFromAudioSampleBuffer(original,0,length),"Fixture creation");
    }
    auto open=[&](const File& file) {
        std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(file.createInputStream().release(),true));
        check(reader && reader->lengthInSamples==length && reader->sampleRate==rate && reader->numChannels==2
              && reader->usesFloatingPointData,"Wrong WAV format or extent");
        return reader;
    };
    auto read=[&](const File& file) {
        AudioBuffer<float> b(2,length);
        check(open(file)->read(&b,0,length,0,true,true),"WAV decoding");
        return b;
    };
    stage::SongRegion left,right;
    left.pan=left.passage.pan=-1;
    left.shape[28]=left.passage.spectrum[28]=1;
    right.pan=right.passage.pan=1;
    right.shape[16]=right.passage.spectrum[16]=1;
    Filter::Target a(left),b(right);
    a.gainDb=12;
    PartExport batch{{{"Snare/OH",a},{"Snare/OH",b}},dir.getChildFile("song parts"),"{\"test\":true}"};
    auto source=open(input);
    auto go=[](double){return true;};
    check(batch.render(*source,go).wasOk(),"Batch render");
    auto first=read(batch.destination.getChildFile("01 - "+PartExport::safeName("Snare/OH")+".wav"));
    auto other=read(batch.destination.getChildFile("02 - "+PartExport::safeName("Snare/OH")+".wav"));
    check(batch.destination.getChildFile("Parts.json").loadFileAsString()==batch.edits,"Edits missing");
    check(batch.render(*source,go).failed(),"Existing folder overwritten");
    PartExport single{{{"Minus",a,Filter::Output::remainder}},dir.getChildFile("minus.wav"),{}};
    check(single.render(*source,go).wasOk(),"Muted mix");
    auto rest=read(single.destination);
    for (int c=0;c<2;++c) for (int i=0;i<length;++i)
        check(std::abs(first.getSample(c,i)+rest.getSample(c,i)-original.getSample(c,i))<.00001f,
              "Mute and stem did not reconstruct both channels including the first and last samples");
    if (length>4096) {
        check(first.getRMSLevel(0,2048,2048)>.12 && other.getRMSLevel(1,2048,2048)>.08 &&
              rest.getRMSLevel(0,2048,2048)<.015 && rest.getRMSLevel(1,2048,2048)>.10,
              "Mute suppressed the wrong sound or did not suppress the target");
        auto& combined=single.tracks.front().target;
        combined.add(right,{}); combined.add(left,{});
        check(single.render(*source,go).wasOk(),"Multi-mute");
        auto both=read(single.destination);
        check(both.getRMSLevel(0,2048,2048)<.015 && both.getRMSLevel(1,2048,2048)<.015,"Overlapping mutes subtracted twice");
    }
    single.destination.replaceWithText("existing");
    check(single.render(*source,[](double p){return p<.6;}).failed() &&
          single.destination.loadFileAsString()=="existing","Cancellation damaged previous file");
    batch.destination=dir.getChildFile("cancelled");
    check(batch.render(*source,[](double p){return p<.7;}).failed() &&
          !batch.destination.exists() && dir.getNumberOfChildFiles(File::findFilesAndDirectories)==3,
          "Cancelled batch left files behind");
}
}
int main() {
    try {test(113); test(512*15); test(512*15+39);}
    catch (const std::exception& e) {std::cerr<<e.what()<<'\n'; return 1;}
}
