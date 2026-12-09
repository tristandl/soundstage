#include "Playback.h"
#include <BinaryData.h>
#include <chrono>
#include <cmath>
#include <utility>

using namespace std::chrono_literals;
Playback::Playback() {
    formats.registerBasicFormats();
    deviceMessage = devices.initialiseWithDefaultDevices(0,2);
}
Playback::~Playback() {
    if (attached) devices.removeAudioCallback(this);
    stopWorkers();
}
void Playback::stopWorkers() { audioWorker.stop(); analysisWorker.stop(); }

juce::String Playback::open(const juce::File& f) {
    return load([this,f]{ return Reader(formats.createReaderFor(f)); }, f.getFileName(), false);
}
void Playback::reference() {
    load([this] {
        auto input = std::make_unique<juce::MemoryInputStream>(
            BinaryData::reference_wav, BinaryData::reference_wavSize, false);
        return Reader(formats.createReaderFor(std::move(input)));
    }, "Reference mix", true);
}
juce::String Playback::load(Factory factory, juce::String title, bool isDemo) {
    auto reader = factory();
    if (!reader) return "Could not decode this file. Choose a stereo WAV or AIFF.";
    if (reader->numChannels != 2) return "This analyser needs a two-channel stereo file.";
    if (reader->lengthInSamples < 1 || !std::isfinite(reader->sampleRate)
        || reader->sampleRate < 1000 || reader->sampleRate > 768000)
        return "Unsupported sample rate or empty audio file.";
    running = false;
    stopWorkers();
    createReader = std::move(factory); fileRate = reader->sampleRate;
    fileLength = reader->lengthInSamples; name = std::move(title); demo = isDemo;
    seek(isDemo ? std::min(1.8,duration()) : 0.0);
    return {};
}
void Playback::audioDeviceAboutToStart(juce::AudioIODevice* device) {
    hardwareRate = device->getCurrentSampleRate();
    block = device->getCurrentBufferSizeSamples();
    latency = device->getOutputLatencyInSamples();
    outputAvailable = device->getActiveOutputChannels().countNumberOfSetBits() >= 2;
    deviceChanged = true;
}
void Playback::audioDeviceStopped() { outputAvailable = false; deviceChanged = true; }
void Playback::pollDevice() {
    if (!deviceChanged.exchange(false) || !createReader) return;
    if (!outputAvailable) { running = false; deviceMessage = "Stereo output unavailable"; return; }
    deviceMessage.clear();
    if (hardwareRate != streamRate) seek(position());
}
int Playback::outputLatencyMs() const {
    return hardwareRate > 0 ? juce::roundToInt(1000.0 * latency / hardwareRate) : 0;
}
double Playback::position() const { return std::min(duration(), origin + consumed.load()/streamRate); }
double Playback::audiblePosition() const {
    auto written = consumed.load();
    auto offset = running && outputAvailable ? latency.load() : 0;
    return std::min(duration(), origin + std::max<juce::int64>(0,written - offset)/streamRate);
}
void Playback::toggle() {
    if (!createReader || !outputAvailable) return;
    if (running) { running = false; return; }
    if (consumed >= streamLength) seek(0);
    running = true;
}
void Playback::seek(double seconds) {
    if (!createReader) return;
    auto resume = running.exchange(false);
    analysisWorker.stop(); // file clock can now be rebased safely
    seconds = std::clamp(seconds, 0.0, duration());
    startAudio(seconds, resume && seconds < duration());
    startAnalysis(seconds);
}
void Playback::startAudio(double seconds, bool resume) {
    if (attached) { devices.removeAudioCallback(this); attached = false; }
    audioWorker.stop();
    auto* device = devices.getCurrentAudioDevice();
    streamRate = device && device->getCurrentSampleRate() > 0 ? device->getCurrentSampleRate() : fileRate;
    auto first = std::clamp<juce::int64>(std::llround(seconds*fileRate),0,fileLength);
    origin = first/fileRate;
    streamLength = std::llround((fileLength-first)*streamRate/fileRate);
    fifo.reset(); consumed = 0; primed = false; shortReads = 0;
    auto reader = createReader();
    if (!reader) { deviceMessage = "The audio file is no longer readable"; return; }
    audioWorker.start([this, first, reader=std::move(reader)](const std::atomic<bool>& cancelled) mutable {
        juce::AudioFormatReaderSource source(reader.release(),true);
        juce::ResamplingAudioSource converted(&source,false,2);
        bool resample = fileRate != streamRate;
        juce::AudioSource* output = resample ? static_cast<juce::AudioSource*>(&converted) : &source;
        converted.setResamplingRatio(fileRate/streamRate);
        output->prepareToPlay(512,streamRate);
        source.setNextReadPosition(first);
        juce::int64 produced = 0;
        juce::AudioBuffer<float> buffer(2,512);
        while (!cancelled.load() && produced < streamLength) {
            int count = int(std::min<juce::int64>(512,streamLength-produced));
            if (fifo.getFreeSpace() < count) { std::this_thread::sleep_for(2ms); continue; }
            output->getNextAudioBlock({&buffer,0,count});
            int a,n,b,m;
            fifo.prepareToWrite(count,a,n,b,m);
            for (int ch=0; ch<2; ++ch) {
                ring.copyFrom(ch,a,buffer,ch,0,n);
                if (m) ring.copyFrom(ch,b,buffer,ch,n,m);
            }
            fifo.finishedWrite(n+m);
            produced += n+m;
            if (produced >= std::min<juce::int64>(2048,streamLength)) primed = true;
        }
        output->releaseResources();
    });
    devices.addAudioCallback(this); attached = true;
    if (!outputAvailable && deviceMessage.isEmpty()) deviceMessage = "Stereo output unavailable";
    running = resume && outputAvailable;
}
void Playback::audioDeviceIOCallbackWithContext(const float* const*,int,float* const* out,int outputs,
                                                int count,const juce::AudioIODeviceCallbackContext&) {
    for (int ch=0; ch<outputs; ++ch) if (out[ch]) juce::FloatVectorOperations::clear(out[ch],count);
    if (!running || !primed || !outputAvailable || hardwareRate != streamRate) return;
    int a,n,b,m;
    fifo.prepareToRead(count,a,n,b,m);
    for (int ch=0; ch<std::min(2,outputs); ++ch) if (out[ch]) {
        juce::FloatVectorOperations::copy(out[ch],ring.getReadPointer(ch,a),n);
        if (m) juce::FloatVectorOperations::copy(out[ch]+n,ring.getReadPointer(ch,b),m);
    }
    fifo.finishedRead(n+m);
    if (consumed.fetch_add(n+m) + n+m >= streamLength) running = false;
    else if (n+m < count) ++shortReads;
}
void Playback::configure(stage::Config c) {
    config = c;
    if (createReader) startAnalysis(audiblePosition());
}
void Playback::startAnalysis(double seconds) {
    analysisWorker.stop();
    { std::lock_guard lock(frameMutex); frames.clear(); sceneResetPending = false; }
    displayed = {};
    recent.clear();
    displayScene = stage::DisplayScene(sceneSettings);
    viewStart = std::llround(seconds*fileRate);
    costMs = 0;
    auto reader = createReader();
    if (!reader) return;
    analysisWorker.start([this,seconds,cfg=config,reader=std::move(reader)](const std::atomic<bool>& cancelled) {
        auto target = std::llround(seconds*fileRate);
        stage::Analyser initial(fileRate,cfg);
        int hop = initial.hop();
        const auto historyHops = juce::int64(std::ceil((historySeconds+.5)*fileRate/hop));
        auto warmupStart = [&](juce::int64 end) {
            return end - std::min(historyHops+1,end/hop+1)*hop;
        };
        juce::int64 cursor = warmupStart(target);
        auto engine = std::make_unique<stage::Analyser>(fileRate,cfg,cursor);
        juce::AudioBuffer<float> buf(2,hop);
        while (!cancelled.load()) {
            juce::int64 clock = std::llround(audiblePosition()*fileRate);
            if (cursor < clock - fileRate && cursor > target) {
                // Overloaded worker. Discard stale analysis, preserve uninterrupted audio.
                target = clock;
                cursor = warmupStart(target);
                {
                    std::lock_guard lock(frameMutex);
                    frames.clear();
                    viewStart = target;
                    sceneResetPending = true;
                }
                engine = std::make_unique<stage::Analyser>(fileRate,cfg,cursor);
            }
            auto latest = std::min<double>(fileLength + hop, clock + 0.12*fileRate)
                        + cfg.lookaheadMs * .001 * fileRate + hop;
            if (cursor > latest) { std::this_thread::sleep_for(3ms); continue; }
            auto start = std::chrono::steady_clock::now();
            buf.clear();
            int offset = int(std::clamp<juce::int64>(-cursor,0,hop));
            auto first = std::max<juce::int64>(0,cursor);
            int count = int(std::clamp<juce::int64>(fileLength-first,0,hop-offset));
            if (count) reader->read(&buf,offset,count,first,true,true);
            auto f = engine->push(buf.getReadPointer(0),buf.getReadPointer(1));
            cursor += hop;
            if (f && f->sample >= 0 && f->sample <= fileLength) {
                std::lock_guard lock(frameMutex);
                frames.push_back(std::move(*f));
                while (frames.back().sample-frames.front().sample > (historySeconds+1)*fileRate) frames.pop_front();
            }
            double elapsed = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            costMs = 0.9*costMs.load() + 0.1*elapsed;
        }
    });
}
stage::Frame Playback::scene(const stage::SceneSettings& settings) {
    auto now = std::llround(audiblePosition()*fileRate);
    std::deque<stage::Frame> ready;
    juce::int64 firstVisible;
    bool reset;
    {
        std::lock_guard lock(frameMutex);
        firstVisible = viewStart;
        reset = std::exchange(sceneResetPending,false);
        while (!frames.empty() && frames.front().sample <= now) {
            ready.push_back(std::move(frames.front()));
            frames.pop_front();
        }
    }
    if (reset) {
        recent.clear();
        displayed = {};
    }
    if (reset || settings != sceneSettings) {
        sceneSettings = settings;
        displayScene = stage::DisplayScene(settings);
        for (const auto& frame : recent) displayed = displayScene.advance(frame,fileRate);
    }
    for (auto& frame : ready) {
        displayed = displayScene.advance(frame,fileRate);
        recent.push_back(std::move(frame));
    }
    while (!recent.empty() && recent.back().sample-recent.front().sample > historySeconds*fileRate)
        recent.pop_front();
    return displayed.sample >= firstVisible ? displayed : stage::Frame{};
}
