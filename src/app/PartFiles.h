#pragma once
#include "PartExport.h"
#include "SongParts.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace partfiles {
// Sample the source bytes so a layout can follow a copied or renamed file
// without reading the entire recording on the message thread.
inline juce::String recordingKey(const juce::File& source) {
    using namespace juce;
    if (source==File{}) return "reference";
    auto stream=source.createInputStream();
    if (!stream) return {};
    const auto length=stream->getTotalLength();
    const int n=int(std::min<int64>(length,4096));
    if (n<=0) return {};
    uint64 hash=14695981039346656037ULL;
    for (auto pos:std::array<int64,3>{0,(length-n)/2,length-n}) {
        std::array<unsigned char,4096> bytes;
        if (!stream->setPosition(pos) || stream->read(bytes.data(),n)!=n) return {};
        for (int i=0;i<n;++i) hash=(hash^bytes[size_t(i)])*1099511628211ULL;
    }
    return String(length)+"-"+String::toHexString(int64(hash));
}

inline juce::String encode(const SongParts& parts,const juce::String& recording) {
    auto* data=new juce::DynamicObject;
    juce::var state(data);
    data->setProperty("format","Soundstage parts 1");
    data->setProperty("recording",recording);
    data->setProperty("search",parts.detections().save());
    data->setProperty("groups",parts.save());
    return juce::JSON::toString(state,true);
}

class ExportWindow final : public juce::ThreadWithProgressWindow {
public:
    ExportWindow(juce::Component& owner,std::unique_ptr<juce::AudioFormatReader> input,PartExport request)
        :ThreadWithProgressWindow("Exporting parts",true,true,-1,"Cancel",&owner),
         reader(std::move(input)),job(std::move(request)) {
        setStatusMessage(juce::String(job.tracks.size())+" stereo WAV"+(job.tracks.size()==1?"":"s")
            +"   /   "+juce::File::descriptionOfSizeInBytes(reader->lengthInSamples*8*juce::int64(job.tracks.size())));
    }
    ~ExportWindow() override { stopThread(-1); }
    void run() override {
        result=job.render(*reader,[this](double progress) {
            setProgress(progress);
            return !threadShouldExit();
        });
        reader.reset();
    }
    void threadComplete(bool cancelled) override {
        using namespace juce;
        if (cancelled) return;
        if (result.failed()) {
            AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon,"Export failed",result.getErrorMessage());
            return;
        }
        auto options=MessageBoxOptions().withTitle("Export complete")
            .withMessage(job.destination.getFullPathName()).withButton("Show in folder").withButton("Done");
        AlertWindow::showAsync(options,[file=job.destination](int choice){ if (choice==1) file.revealToUser(); });
    }
private:
    std::unique_ptr<juce::AudioFormatReader> reader;
    PartExport job;
    juce::Result result=juce::Result::ok();
};
}
