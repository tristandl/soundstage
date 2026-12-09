#include "Analysis.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <chrono>
#include <iostream>

int main(int argc,char** argv) {
    if (argc<2 || argc>3) {std::cerr<<"Usage: soundstage_analyse <stereo-file> [lookahead-ms]\n"; return 2;}
    try {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        auto file=juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[1]));
        std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));
        if (!reader || reader->numChannels!=2 || reader->lengthInSamples<1) {
            std::cerr<<"Expected a readable two-channel audio file.\n"; return 2;
        }
        stage::Config c;
        if (argc==3) c.lookaheadMs=std::stoi(argv[2]);
        stage::Analyser analyser(reader->sampleRate,c);
        auto hop=analyser.hop(); juce::AudioBuffer<float> input(2,hop);
        auto total=reader->lengthInSamples;
        std::cout<<"sample,time_s,id,left,right,pan,centre_hz,low_hz,high_hz,level_db,relative_db,coherence,side_fraction,"
                     "direct_power,reflected_power,delay_evidence,lf_fraction,hf_fraction,lf_loss,hf_loss,depth,confidence,releasing,rms_dbfs,below_loudest_db\n";
        double ms=0; int processed=0, emitted=0;
        for (juce::int64 cursor=0;cursor<total+hop+reader->sampleRate*c.lookaheadMs*.001;cursor+=hop) {
            input.clear();
            int count=int(std::clamp<juce::int64>(total-cursor,0,hop));
            if (count && !reader->read(&input,0,count,cursor,true,true)) {std::cerr<<"Read failed\n"; return 1;}
            auto start=std::chrono::steady_clock::now();
            auto frame=analyser.push(input.getReadPointer(0),input.getReadPointer(1));
            ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(); ++processed;
            if (!frame || frame->sample>total+hop-1) continue;
            ++emitted;
            for (auto& o : frame->objects) {
                std::cout<<frame->sample<<','<<frame->sample/reader->sampleRate<<','<<o.id<<','<<o.left<<','<<o.right
                    <<','<<o.pan<<','<<o.centreHz<<','<<o.lowHz<<','<<o.highHz<<','<<o.levelDb<<','<<o.relativeDb
                    <<','<<o.coherence<<','<<o.sideFraction<<','<<o.directPower<<','<<o.reflectedPower<<','<<o.delayedEvidence
                    <<','<<o.lowFraction<<','<<o.highFraction<<','<<o.lowLoss<<','<<o.highLoss<<','<<stage::depth(o,{})
                    <<','<<o.confidence<<','<<o.releasing<<','<<o.rmsDbfs<<','<<o.belowLoudestDb<<'\n';
            }
        }
        std::cerr<<emitted<<" frames; "<<ms/processed<<" ms DSP/hop; "<<1000*hop/reader->sampleRate<<" ms hop\n";
    } catch (const std::exception& e) {std::cerr<<e.what()<<"\n"; return 2;}
}
