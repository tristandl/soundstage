#include "Playback.h"
#include "../core/PlaybackTiming.h"
#include <BinaryData.h>
#include <chrono>
#include <cmath>
#include <utility>

using namespace std::chrono_literals;
// A separate output ring is written by the same worker as the dry FIFO.
// Both are indexed from the first *resampled* sample after the latest seek.
// This permits rendering a new mask against already buffered dry audio while
// paused, without waiting for the FIFO to drain or restarting the transport.
struct Playback::SoloBuffer {
    using Filter=stage::SpectralSolo;
    const Filter::Target target;
    Filter filter;
    juce::AudioBuffer<float> audio{2,capacity};
    juce::int64 input{};
    std::atomic<juce::int64> ready{};
    SoloBuffer(double rate,const Filter::Target& t,bool mute)
        :target(t),filter(rate,target,mute ? Filter::Output::remainder : Filter::Output::audition) {
        audio.clear();
    }
    void render(const juce::AudioBuffer<float>& dry,juce::int64 produced,juce::int64 length) {
        constexpr int hop=Filter::hop;
        std::array<float,hop> left{},right{},outL{},outR{};
        // Use the dry FIFO's read-ahead to absorb synthesis latency. The last
        // partial block and the overlap tail are padded with digital silence.
        while (input-Filter::latency<length && (input+hop<=produced || produced==length)) {
            for (int i=0;i<hop;++i) {
                const int index=int((input+i)%capacity);
                left[i]=input+i<length ? dry.getSample(0,index) : 0.f;
                right[i]=input+i<length ? dry.getSample(1,index) : 0.f;
            }
            filter.process(left.data(),right.data(),outL.data(),outR.data());
            const auto start=input-Filter::latency;
            input+=hop;
            if (start<ready.load()) continue;
            const auto end=std::min(length,start+hop);
            for (int i=0;i<end-start;++i) {
                const int index=int((start+i)%capacity);
                audio.setSample(0,index,outL[i]);
                audio.setSample(1,index,outR[i]);
            }
            ready=end;
        }
    }
};

Playback::Playback() {
    formats.registerBasicFormats();
    deviceMessage = devices.initialiseWithDefaultDevices(0,2);
}
Playback::~Playback() {
    if (attached) devices.removeAudioCallback(this);
    stopWorkers();
}
void Playback::stopWorkers() { audioWorker.stop(); analysisWorker.stop(); scanWorker.stop(); }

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
    if (!reader) return "Could not decode this file. Choose a stereo WAV, AIFF or MP3.";
    if (reader->numChannels != 2) return "This analyser needs a two-channel stereo file.";
    if (reader->lengthInSamples < 1 || !std::isfinite(reader->sampleRate)
        || reader->sampleRate < 1000 || reader->sampleRate > 768000)
        return "Unsupported sample rate or empty audio file.";
    running = false;
    requestedMonitor=0;
    stopWorkers();
    createReader = std::move(factory); fileRate = reader->sampleRate;
    fileLength = reader->lengthInSamples; name = std::move(title); demo = isDemo;
    seek(isDemo ? std::min(1.8,duration()) : 0.0);
    scanSong();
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
    const double now=juce::Time::getMillisecondCounterHiRes()*.001;
    const auto seconds=stage::audibleStreamSeconds(now,outputEpoch.load(),streamRate,
                                                  resumeSample.load(),consumed.load());
    return std::min(duration(),origin+seconds);
}
void Playback::toggle() {
    if (!createReader || !outputAvailable) return;
    if (running) { running = false; return; }
    if (consumed >= streamLength) seek(0);
    resumeSample = consumed.load();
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
    outputEpoch = std::numeric_limits<double>::quiet_NaN();
    timestamped = false; resumeSample = 0;
    activeMonitor=requestedMonitor.load(); rampLeft=0;
    // The previous worker and callback have both stopped. A seek starts a
    // fresh overlap history, keeping only the chosen spectral profile.
    for (int i=0;i<2;++i) {
        if (activeMonitor==firstSolo+i) {
            solos[i]=std::make_shared<SoloBuffer>(streamRate,solos[i]->target,mutedMix);
            solos[i]->filter.startAt(origin);
        } else solos[i].reset();
    }
    monitorGains.fill(0); monitorGains[activeMonitor]=1;
    fifo.reset(); consumed = 0; primed = false; shortReads = 0;
    auto reader = createReader();
    if (!reader) { deviceMessage = "The audio file is no longer readable"; return; }
    audioWorker.start([this, first, reader=std::move(reader)](const std::atomic<bool>& cancelled) mutable {
        juce::ScopedNoDenormals noDenormals;
        stage::PercussionBank bandpass(streamRate);
        juce::AudioFormatReaderSource source(reader.release(),true);
        juce::ResamplingAudioSource converted(&source,false,2);
        bool resample = fileRate != streamRate;
        juce::AudioSource* output = resample ? static_cast<juce::AudioSource*>(&converted) : &source;
        converted.setResamplingRatio(fileRate/streamRate);
        output->prepareToPlay(512,streamRate);
        source.setNextReadPosition(first);
        juce::int64 produced = 0;
        juce::AudioBuffer<float> buffer(2,512),filtered(wetChannels,512);
        while (!cancelled.load()) {
            const bool solo=monitoringParts();
            if (solo) prepareSolo(produced);
            const auto lead=2048+(solo ? stage::SpectralSolo::latency : 0);
            if (!primed && produced>=std::min<juce::int64>(lead,streamLength)) primed=true;
            int count = int(std::min<juce::int64>(512,streamLength-produced));
            if (!count || fifo.getFreeSpace() < count) { std::this_thread::sleep_for(2ms); continue; }
            output->getNextAudioBlock({&buffer,0,count});
            for (int i=0;i<count;++i) {
                const auto wet=bandpass.sample(buffer.getSample(0,i),buffer.getSample(1,i));
                for (size_t band=0;band<wet.size();++band)
                    for (int ch=0;ch<2;++ch) filtered.setSample(int(2*band)+ch,i,wet[band][ch]);
            }
            int a,n,b,m;
            fifo.prepareToWrite(count,a,n,b,m);
            for (int ch=0; ch<2; ++ch) {
                ring.copyFrom(ch,a,buffer,ch,0,n);
                if (m) ring.copyFrom(ch,b,buffer,ch,n,m);
            }
            for (int k=0;k<wetChannels;++k) {
                ring.copyFrom(2+k,a,filtered,k,0,n);
                if (m) ring.copyFrom(2+k,b,filtered,k,n,m);
            }
            fifo.finishedWrite(n+m);
            produced += n+m;
        }
        output->releaseResources();
    });
    devices.addAudioCallback(this); attached = true;
    if (!outputAvailable && deviceMessage.isEmpty()) deviceMessage = "Stereo output unavailable";
    running = resume && outputAvailable;
}
void Playback::prepareSolo(juce::int64 produced) {
    std::shared_ptr<SoloBuffer> buffer;
    {
        std::lock_guard lock(soloMutex);
        const auto mode=requestedMonitor.load();
        if (mode<firstSolo) return;
        buffer=solos[mode-firstSolo];
    }
    buffer->render(ring,produced,streamLength);
}

void Playback::switchMonitor(int mode) {
    requestedMonitor=mode;
    if (!playing()) {
        activeMonitor=mode;
        monitorGains.fill(0);
        monitorGains[mode]=1;
        rampLeft=0;
    }
}
void Playback::listenToPart(const stage::SpectralSolo::Target& target,bool mute) {
    auto buffer=std::make_shared<SoloBuffer>(streamRate,target,mute);
    mutedMix=mute;
    // Only the GUI thread replaces a slot. The reader holds a shared pointer
    // during rendering and the audio callback reads the slot directly.
    const juce::ScopedLock callback(devices.getAudioCallbackLock());
    std::lock_guard lock(soloMutex);
    buffer->input=consumed.load();
    buffer->filter.startAt(origin+buffer->input/streamRate);
    buffer->ready=buffer->input;
    solos[nextSolo]=std::move(buffer);
    switchMonitor(firstSolo+nextSolo);
    nextSolo=1-nextSolo;
}
void Playback::listenToBand(int band,int channel) {
    const juce::ScopedLock callback(devices.getAudioCallbackLock());
    switchMonitor(channel>=0 && channel<3 && band>=0 && band<int(stage::percussionBands.size())
        ? 1+3*band+channel : 0);
}
void Playback::renderOutput(float* const* out,int outputs,int offset,int first,int count) {
    const int channels=std::min(2,outputs);
    int i=0;
    for (;i<count && rampLeft>0;++i) {
        for (int mode=0;mode<monitorModes;++mode)
            monitorGains[mode]+=((mode==activeMonitor ? 1.f : 0.f)-monitorGains[mode])/rampLeft;
        --rampLeft;
        for (int ch=0;ch<channels;++ch) {
            if (!out[ch]) continue;
            float value=monitorGains[0]*ring.getSample(ch,first+i);
            for (int band=0;band<int(stage::percussionBands.size());++band) {
                const int k=2+2*band;
                value+=monitorGains[1+3*band+ch]*ring.getSample(k+ch,first+i);
                value+=monitorGains[3+3*band]*.5f*(ring.getSample(k,first+i)-ring.getSample(k+1,first+i));
            }
            for (int slot=0;slot<2;++slot) {
                const float gain=monitorGains[firstSolo+slot];
                if (gain>0 && solos[slot] && consumed.load()+offset+i<solos[slot]->ready.load())
                    value+=gain*solos[slot]->audio.getSample(ch,first+i);
            }
            out[ch][offset+i]=value;
        }
    }
    for (int ch=0;ch<channels && i<count;++ch) {
        if (!out[ch]) continue;
        const int lane=(activeMonitor-1)%3;
        const int left=2+2*((activeMonitor-1)/3);
        if (activeMonitor>=firstSolo) {
            const auto& solo=solos[activeMonitor-firstSolo]->audio;
            juce::FloatVectorOperations::copy(out[ch]+offset+i,solo.getReadPointer(ch,first+i),count-i);
        } else if (activeMonitor && lane==2) {
            for (int j=i;j<count;++j) out[ch][offset+j]=.5f*(ring.getSample(left,first+j)-ring.getSample(left+1,first+j));
        } else if (!activeMonitor || ch==lane) {
            const int source=activeMonitor ? left+ch : ch;
            juce::FloatVectorOperations::copy(out[ch]+offset+i,ring.getReadPointer(source,first+i),count-i);
        }
    }
}
void Playback::preview(Loop next,bool restart) {
    const juce::ScopedLock callback(devices.getAudioCallbackLock());
    previewing=true;
    if (!restart && loop==next) return;
    if (next && loop && next->getNumSamples()!=loop->getNumSamples()) restart=true;
    previousLoop=restart ? nullptr : loop;
    loop=std::move(next);
    if (restart) loopPosition=0;
    fadeSamples=fadeLeft=std::max(1,int(.008*streamRate));
}
void Playback::endPreview() {
    const juce::ScopedLock callback(devices.getAudioCallbackLock());
    previewing=false;
    loop.reset(); previousLoop.reset();
    loopPosition=0;
}
void Playback::renderPreview(float* const* out,int channels,int count) {
    if (!loop && (!previousLoop || !fadeLeft)) return;
    const int length=(loop ? loop : previousLoop)->getNumSamples();
    int pos=loopPosition.load()%length;
    for (int i=0;i<count;++i) {
        if (!loop && !fadeLeft) break;
        const float fade=float(fadeLeft)/fadeSamples;
        for (int ch=0;ch<std::min(2,channels);++ch) {
            if (!out[ch]) continue;
            const float old=fadeLeft && previousLoop ? previousLoop->getSample(ch,pos) : 0;
            const float next=loop ? loop->getSample(ch,pos) : 0;
            out[ch][i]=std::lerp(next,old,fade);
        }
        if (fadeLeft) --fadeLeft;
        if (++pos>=length) pos=0;
    }
    loopPosition=pos;
}

void Playback::audioDeviceIOCallbackWithContext(const float* const*,int,float* const* out,int outputs,
                                                int count,const juce::AudioIODeviceCallbackContext& context) {
    for (int ch=0; ch<outputs; ++ch) if (out[ch]) juce::FloatVectorOperations::clear(out[ch],count);
    if (previewing) {
        if (outputAvailable && hardwareRate==streamRate) renderPreview(out,outputs,count);
        return;
    }
    if (!running || !primed || !outputAvailable || hardwareRate != streamRate) return;
    int a,n,b,m;
    int target=requestedMonitor.load();
    int available=count;
    if (target>=firstSolo) {
        const auto ready=solos[target-firstSolo]->ready.load()-consumed.load();
        // Continue the dry mix until a click during playback has primed its
        // first block. A paused selection must start directly in solo.
        if (ready<count && activeMonitor==0 && ready<streamLength-consumed.load()) target=0;
        else available=int(std::clamp<juce::int64>(ready,0,count));
    }
    fifo.prepareToRead(available,a,n,b,m);
    if (target!=activeMonitor) { activeMonitor=target; rampLeft=std::max(1,int(.010*streamRate)); }
    renderOutput(out,outputs,0,a,n);
    if (m) renderOutput(out,outputs,n,b,m);
    if (n+m>0) {
        const double now=juce::Time::getMillisecondCounterHiRes()*.001;
        const double host=context.hostTimeNs ? double(*context.hostTimeNs)*1e-9 : 0.0;
        const bool valid=stage::validOutputTime(now,host);
        // Both routes anchor the first sample of this block to its playback time.
        const double firstAt=valid ? host : now+latency.load()/streamRate;
        outputEpoch=firstAt-consumed.load()/streamRate;
        timestamped=valid;
    }
    fifo.finishedRead(n+m);
    if (consumed.fetch_add(n+m) + n+m >= streamLength) running = false;
    else if (n+m < count) ++shortReads;
}
bool Playback::configure(stage::Config c) {
    if (config==c) return false;
    config = c;
    if (createReader) { startAnalysis(audiblePosition()); scanSong(); }
    return true;
}
std::shared_ptr<const stage::SongIndex> Playback::songIndex() const {
    std::lock_guard lock(scanMutex); return scanResult;
}
void Playback::scanSong() {
    scanWorker.stop();
    { std::lock_guard lock(scanMutex); scanResult.reset(); }
    scanPercent=0;
    auto reader=createReader ? createReader() : Reader{};
    if (!reader) { scanPercent=-1; return; }
    scanWorker.start([this,reader=std::move(reader),cfg=config](const std::atomic<bool>& cancelled) {
        try {
            const double rate=reader->sampleRate;
            const auto length=reader->lengthInSamples;
            stage::Analyser analyser(rate,cfg);
            const int hop=analyser.hop();
            stage::SongSurvey survey(hop/rate,rate,cfg.fftSize);
            juce::AudioBuffer<float> buf(2,hop);
            const auto end=length+cfg.fftSize+std::llround(rate*cfg.lookaheadMs*.001)+hop;
            for (juce::int64 pos=0;pos<end;pos+=hop) {
                if (cancelled.load()) return;
                buf.clear();
                const int count=int(std::clamp<juce::int64>(length-pos,0,hop));
                if (count && !reader->read(&buf,0,count,pos,true,true)) { scanPercent=-1; return; }
                auto f=analyser.push(buf.getReadPointer(0),buf.getReadPointer(1));
                if (f && f->energySample>=0 && f->energySample<length) survey.observe(*f);
                scanPercent=std::min(99,int(100.*pos/length));
            }
            auto result=std::make_shared<stage::SongIndex>(survey.finish());
            if (cancelled.load()) return;
            { std::lock_guard lock(scanMutex); scanResult=std::move(result); }
            scanPercent=100;
        } catch (const std::exception&) { scanPercent=-1; }
    });
}
void Playback::startAnalysis(double seconds) {
    analysisWorker.stop();
    { std::lock_guard lock(frameMutex); frames.clear(); sceneResetPending = false; }
    rendered.clear();
    recent.clear(); sceneAge=0;
    ++sceneGeneration;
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
            // Retain the scan's hop grid after seeking so short transients
            // and harmonic stacks are measured in the same FFT windows.
            return std::max<juce::int64>(0,end/hop-historyHops-1)*hop;
        };
        juce::int64 cursor = warmupStart(target);
        auto engine = std::make_unique<stage::Analyser>(fileRate,cfg,cursor);
        bool queuedEnd=false;
        juce::AudioBuffer<float> buf(2,hop);
        while (!cancelled.load()) {
            juce::int64 clock = std::llround(audiblePosition()*fileRate);
            if (cursor < clock - fileRate && cursor > target) {
                // Overloaded worker. Discard stale analysis, preserve uninterrupted audio.
                target = clock;
                queuedEnd=false;
                cursor = warmupStart(target);
                {
                    std::lock_guard lock(frameMutex);
                    frames.clear();
                    viewStart = target;
                    sceneResetPending = true;
                }
                engine = std::make_unique<stage::Analyser>(fileRate,cfg,cursor);
            }
            auto latest = std::min<double>(fileLength,clock+.62*fileRate)
                        + cfg.fftSize + cfg.lookaheadMs*.001*fileRate + 2*hop;
            if (cursor > latest) { std::this_thread::sleep_for(3ms); continue; }
            auto start = std::chrono::steady_clock::now();
            buf.clear();
            int count = int(std::clamp<juce::int64>(fileLength-cursor,0,hop));
            if (count) reader->read(&buf,0,count,cursor,true,true);
            auto f = engine->push(buf.getReadPointer(0),buf.getReadPointer(1));
            cursor += hop;
            if (f && f->energySample >= 0 && !queuedEnd) {
                // Associate the scene with the measured acoustic energy inside
                // the Hann window. The engine's export retains window-end time.
                f->sample=std::min<std::int64_t>(f->energySample,fileLength);
                queuedEnd=f->sample==fileLength;
                std::lock_guard lock(frameMutex);
                frames.push_back(std::move(*f));
                while (frames.back().sample-frames.front().sample > (historySeconds+1)*fileRate) frames.pop_front();
            }
            double elapsed = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            costMs = 0.9*costMs.load() + 0.1*elapsed;
        }
    });
}
stage::Frame Playback::scene(const stage::SceneSettings& settings,double trimMs) {
    const auto target=std::llround(stage::pictureTime(audiblePosition(),trimMs,duration())*fileRate);
    std::deque<stage::Frame> ready;
    juce::int64 firstVisible;
    bool reset;
    {
        std::lock_guard lock(frameMutex);
        firstVisible = viewStart;
        reset = std::exchange(sceneResetPending,false);
        ready.swap(frames);
    }
    if (reset) recent.clear();
    if (reset || settings != sceneSettings) {
        sceneSettings=settings;
        ++sceneGeneration;
        displayScene=stage::DisplayScene(settings);
        rendered.clear();
        for (const auto& frame : recent) rendered.push_back(displayScene.advance(frame,fileRate));
    }
    for (auto& frame : ready) {
        if (!recent.empty() && frame.sample<=recent.back().sample) continue;
        rendered.push_back(displayScene.advance(frame,fileRate));
        recent.push_back(std::move(frame));
    }
    while (!recent.empty() && recent.back().sample-recent.front().sample>(historySeconds+1)*fileRate) {
        recent.pop_front(); rendered.pop_front();
    }
    sceneAge=0;
    preparing=rendered.empty() || rendered.back().sample<firstVisible;
    if (preparing) return {};
    auto next=std::upper_bound(rendered.begin(),rendered.end(),target,
        [](auto sample,const auto& frame){return sample<frame.sample;});
    if (next==rendered.begin()) return {};
    const auto& result=*std::prev(next);
    sceneAge=1000.0*(target-result.sample)/fileRate;
    return result;
}

const stage::Frame* Playback::measuredFrame(std::int64_t sample) const {
    auto it=std::lower_bound(recent.begin(),recent.end(),sample,
        [](const auto& frame,auto t){return frame.sample<t;});
    return it!=recent.end() && it->sample==sample ? &*it : nullptr;
}

void Playback::percussionHistory(std::vector<stage::PercussionPoint>& history,std::int64_t pictureSample) const {
    history.clear();
    const auto start=pictureSample-std::llround(2*fileRate)-config.fftSize;
    auto first=std::lower_bound(recent.begin(),recent.end(),start,
        [](const stage::Frame& frame,auto sample){return frame.percussion.sample<sample;});
    for (;first!=recent.end() && first->percussion.sample<=pictureSample+config.fftSize;++first)
        history.push_back(first->percussion);
}
