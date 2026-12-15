#include "../src/app/PartExport.h"
#include "../src/app/SplitPreview.h"
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace juce;
namespace {
void check(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void suggestions() {
    using Axis=SongParts::Axis;
    SplitPreview::Profile independent,harmonics,pan,narrow;
    for (int j=0;j<40;++j) {
        const float hit=j%2 ? 1.f : .01f;
        independent.add(110,hit,j); independent.add(900,1.01f-hit,j);
        harmonics.add(110,hit,j); harmonics.add(880,hit,j);
        pan.add(.20f,hit,j); pan.add(.70f,hit,j);
        narrow.add(.03f,hit,j); narrow.add(.04f,hit,j);
    }
    const auto cut=independent.suggest(Axis::frequency,{112,150,900});
    check(cut.clear() && cut.point>200 && cut.point<550,"A clear gap between separate rhythms was missed");
    check(!harmonics.suggest(Axis::frequency,{112,150,880}).clear(),"Synchronous harmonics looked like two instruments");
    check(independent.suggest(Axis::frequency,{112,150,180}).point<=180,"Suggestion escaped the measured example");
    const auto stereo=pan.suggest(Axis::pan,{.21f,.25f,.70f});
    check(stereo.clear() && stereo.point>.3f && stereo.point<.6f,"Two sounds on the right should split on the right");
    check(!narrow.suggest(Axis::pan,{.031f,.035f,.04f}).clear(),"Small stereo jitter looked like two parts");
}
// Both instruments play at centre. Their partials interleave, and both
// contain 750 Hz. Only after the opening four seconds do their entries differ.
void timingSplit() {
    using Filter=stage::SpectralSolo;
    constexpr int rate=48000,n=rate*18;
    TemporaryFile song(".wav");
    WavAudioFormat wav;
    AudioBuffer<float> audio(2,n);
    for (int i=0;i<n;++i) {
        const double phase=2*std::numbers::pi*i/rate;
        const int beat=i/rate;
        const bool first=beat<4 || beat%3!=2,second=beat<4 || beat%3!=1;
        const double shared=.04*std::sin(phase*750);
        const auto a=shared+.12*std::sin(phase*234.375)+.10*std::sin(phase*1500);
        const auto b=shared+.10*std::sin(phase*468.75)+.12*std::sin(phase*3000);
        const auto v=float((first ? a : 0)+(second ? b : 0));
        for (int ch=0;ch<2;++ch) audio.setSample(ch,i,v);
    }
    {
        std::unique_ptr<AudioFormatWriter> writer(wav.createWriterFor(song.getFile().createOutputStream().release(),rate,2,32,{},0));
        check(writer && writer->writeFromAudioSampleBuffer(audio,0,n),"Could not write timing fixture");
    }
    auto open=[&]{return std::unique_ptr<AudioFormatReader>(wav.createReaderFor(song.getFile().createInputStream().release(),true));};
    auto reader=open();
    stage::SongRegion region;
    region.shape.fill(1);
    Filter::Target target(region);
    check(!SplitPreview::learn(*reader,target,[](int p){return p<5;}).model,"Cancelled training returned a model");
    auto result=SplitPreview::learn(*reader,target,[](int){return true;});
    const auto& m=result.model;
    check(m && m->example[0]>4 && m->example[1]>4,"Missed separate entries outside the loop");
    check(m->share(750,m->activity(4.5))>.95 && m->share(750,m->activity(5.5))<.05,
          "Shared frequency did not follow the active sound");
    SongParts::Targets targets{target,target};
    for (int side=0;side<2;++side) targets[side].masks[0].timing={m,bool(side)};
    auto clip=SplitPreview::load(open(),rate,0,target);
    auto pair=clip->render(targets);
    auto level=[&](const auto& buffer,double hz) {
        double sum=0;
        for (int i=rate;i<3*rate;++i) sum+=buffer->getSample(0,i)*std::sin(2*std::numbers::pi*i*hz/rate);
        return std::abs(sum)/rate;
    };
    for (auto hz:{234.375,1500.}) check(level(pair.a,hz)>.07 && level(pair.b,hz)<.01,"Lost A during overlap");
    for (auto hz:{468.75,3000.}) check(level(pair.b,hz)>.07 && level(pair.a,hz)<.01,"Lost B during overlap");
    auto together=targets[0]; together.masks.push_back(targets[1].masks.front());
    auto seek=SplitPreview::load(open(),44100,3.8,target);
    auto children=seek->render(targets);
    auto group=seek->render({together,target});
    const auto rms=[](const auto& clip,int t){return clip->getRMSLevel(0,t,8192);};
    check(rms(children.a,20000)>10*rms(children.b,20000) && rms(children.b,65000)>10*rms(children.a,65000),
          "A seek or sample-rate change moved the timing mask");
    for (int i=0;i<seek->input.getNumSamples();++i) {
        const float original=seek->original->getSample(0,i);
        check(std::abs(original-children.a->getSample(0,i)-children.b->getSample(0,i))<.00002f &&
              std::abs(original-group.a->getSample(0,i))<.00002f,"Timing solos did not reconstruct their parent");
    }
    auto early=target,late=target;
    early.masks[0].span.end=5.;
    late.masks[0].span.start=5.;
    const auto moved=seek->render({early,late});
    auto both=early;
    both.masks.push_back(late.masks[0]);
    const auto unionAudio=seek->render({both,target});
    check(rms(moved.a,20000)>.01 && rms(moved.b,20000)<1.e-7 &&
          rms(moved.a,65000)<1.e-7 && rms(moved.b,65000)>.01,
          "Playhead-relative or device-rate timing moved the passage");
    for (int i=0;i<seek->input.getNumSamples();++i)
        check(std::abs(unionAudio.a->getSample(0,i)-unionAudio.b->getSample(0,i))<.00001f,
              "Soloing both rows changed the sound across a local edit");
    std::vector<stage::TimingSplit::Spectrum> togetherOnly(400);
    for (int i=0;i<400;++i) {
        const float power=.05f+(i%23)/23.f;
        togetherOnly[i][20]=power; togetherOnly[i][53]=.6f*power;
        togetherOnly[i][98]=.9f*power; togetherOnly[i][103]=.04f*power;
    }
    check(!stage::learnTiming(std::move(togetherOnly),.032,[]{return false;}).model,"Synchronous sounds were forced apart");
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
    Filter::Target unionMask(left);
    unionMask.add(right,{});
    auto clip=SplitPreview::load(open(input),rate,120.,unionMask);
    check(clip && clip->start==0 && clip->original->getNumSamples()==length,"Short loop timing or tail");
    auto pair=clip->render({a,b});
    if (length>4096) {
        check(pair.audible() && pair.powerA>pair.powerB,"Incorrect preview energy");
        check(pair.a->getRMSLevel(0,2048,2048)>.12 && pair.b->getRMSLevel(1,2048,2048)>.08 &&
              pair.a->getRMSLevel(1,2048,2048)<.01 && pair.b->getRMSLevel(0,2048,2048)<.01,
              "Preview mixed up the two solo targets");
        check(!clip->render({a,{}}).audible(),"A silent half should not be accepted");
        const auto stereo=clip->pan.suggest(SongParts::Axis::pan,{-.9f,0,.9f});
        check(stereo.clear() && std::abs(stereo.point)<.25f,"Stereo suggestion missed the gap between the soloed channels");
        auto converted=SplitPreview::load(open(input),48000,-1,unionMask);
        check(converted && converted->original->getNumSamples()==roundToInt(length*48000./rate)
              && converted->render({a,b}).audible(),"Listening at a different output rate lost a part");
    }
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
    if (length>7000) {
        auto passage=a;
        passage.masks.front().span.end=.08;
        single.tracks.front().target=passage;
        check(single.render(*source,go).wasOk(),"Passage mute export");
        auto muted=read(single.destination);
        single.tracks.front().output=Filter::Output::stem;
        check(single.render(*source,go).wasOk(),"Passage solo export");
        auto stem=read(single.destination);
        check(stem.getRMSLevel(0,500,1500)>.12 && stem.getRMSLevel(0,5500,1000)<1.e-7,
              "WAV export ignored the edited range");
        for (int ch=0;ch<2;++ch) for (int i=0;i<length;++i)
            check(std::abs(stem.getSample(ch,i)+muted.getSample(ch,i)-original.getSample(ch,i))<.00001f,
                  "The local mute and solo did not reconstruct the recording");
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
    try {suggestions(); timingSplit(); test(113); test(512*15); test(512*15+39);}
    catch (const std::exception& e) {std::cerr<<e.what()<<'\n'; return 1;}
}
