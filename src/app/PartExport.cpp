#include "PartExport.h"

using namespace juce;

String PartExport::safeName(String name) {
    auto clean=File::createLegalFileName(name).removeCharacters("\r\n\t").trim().substring(0,52);
    return clean.isEmpty() || clean=="." || clean==".." ? "Part" : clean;
}

Result PartExport::render(AudioFormatReader& reader,const std::function<bool(double)>& keepGoing) const {
    const bool batch=edits.isNotEmpty();
    const auto length=reader.lengthInSamples;
    if (tracks.empty() || (!batch && tracks.size()!=1) || length<=0 || reader.numChannels!=2)
        return Result::fail("Choose a stereo recording and at least one part.");
    const auto free=destination.getParentDirectory().getBytesFreeOnVolume();
    const auto bytes=double(tracks.size())*(length*8.0+4096);
    if (free>0 && bytes>free)
        return Result::fail("Not enough free space. The WAV files need about "+File::descriptionOfSizeInBytes(int64(bytes))+".");
    TemporaryFile staging(destination);
    const auto& path=staging.getFile();
    if (batch && (destination.exists() || path.createDirectory().failed()))
        return Result::fail("Could not create a new parts folder.");

    struct Sink {
        Filter filter;
        std::unique_ptr<AudioFormatWriter> writer;
        Sink(double rate,const Track& track):filter(rate,track.target,track.output) {}
    };
    std::vector<std::unique_ptr<Sink>> sinks;
    WavAudioFormat format;
    for (const auto& track:tracks) {
        if (track.target.masks.empty()) return Result::fail("No spectral selection for "+track.name+".");
        const auto number=String(int(sinks.size()+1)).paddedLeft('0',2);
        const auto file=batch ? path.getChildFile(number+" - "+safeName(track.name)+".wav") : path;
        auto stream=file.createOutputStream();
        if (!stream) return Result::fail("Could not write "+file.getFileName()+".");
        auto& sink=sinks.emplace_back(std::make_unique<Sink>(reader.sampleRate,track));
        sink->writer.reset(format.createWriterFor(stream.get(),reader.sampleRate,2,32,{},0));
        if (!sink->writer) return Result::fail("Could not create a stereo WAV writer.");
        stream.release(); // The writer owns the stream.
    }

    // Decode the original once. Pad the final hop, discard synthesis latency
    // and flush the overlap tail so every stem starts at sample zero.
    constexpr int hop=Filter::hop;
    AudioBuffer<float> input(2,hop),output(2,hop);
    for (int64 pos=0;pos<length+Filter::latency;pos+=hop) {
        if (!keepGoing(double(pos)/(length+Filter::latency))) return Result::fail("Export cancelled.");
        input.clear();
        const auto count=int(std::clamp<int64>(length-pos,0,hop));
        if (count && !reader.read(&input,0,count,pos,true,true))
            return Result::fail("Could not read the recording.");
        const auto start=pos-Filter::latency;
        for (auto& sink:sinks) {
            sink->filter.process(input.getReadPointer(0),input.getReadPointer(1),
                                 output.getWritePointer(0),output.getWritePointer(1));
            if (start>=0 && !sink->writer->writeFromAudioSampleBuffer(output,0,int(std::min<int64>(hop,length-start))))
                return Result::fail("Could not finish writing the WAV files. Check free space.");
        }
    }
    for (auto& sink:sinks)
        if (!sink->writer->flush()) return Result::fail("Could not finish the WAV header.");
    sinks.clear();
    if (!keepGoing(1.)) return Result::fail("Export cancelled.");
    if (batch) {
        if (!path.getChildFile("Parts.json").replaceWithText(edits) || destination.exists() || !path.moveFileTo(destination))
            return Result::fail("Could not save the parts folder.");
    } else if (!staging.overwriteTargetFileWithTemporary()) {
        return Result::fail("Could not save "+destination.getFileName()+".");
    }
    return Result::ok();
}
