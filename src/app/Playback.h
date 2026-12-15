#pragma once
#include "../core/DisplayScene.h"
#include "../core/SpectralSolo.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <limits>
#include <thread>

class Playback final : private juce::AudioIODeviceCallback {
public:
    Playback();
    ~Playback() override;
    juce::String open(const juce::File&);
    void reference();
    void toggle();
    void seek(double seconds);
    bool configure(stage::Config);
    std::shared_ptr<const stage::SongIndex> songIndex() const;
    int scanProgress() const { return scanPercent.load(); }
    void scanSong();
    const auto& measurements() const { return recent; }
    const stage::Frame* measuredFrame(std::int64_t pictureSample) const;
    void pollDevice();
    double position() const;
    double audiblePosition() const;
    bool playing() const { return running.load(); }
    double duration() const { return fileRate ? fileLength / fileRate : 0; }
    double sampleRate() const { return fileRate; }
    const juce::String& title() const { return name; }
    bool isReference() const { return demo; }
    const juce::String& deviceError() const { return deviceMessage; }
    stage::Frame scene(const stage::SceneSettings&, double trimMs=0);
    uint64_t trackGeneration() const { return sceneGeneration; }
    bool hasDeviceTimestamp() const { return timestamped.load(); }
    bool preparingScene() const { return preparing; }
    double frameAgeMs() const { return sceneAge; }
    void listenToBand(int band,int channel);
    std::unique_ptr<juce::AudioFormatReader> exportReader() const { return createReader ? createReader() : nullptr; }
    void listenToPart(const stage::SpectralSolo::Target&,bool mute=false);
    bool monitoringParts() const { return requestedMonitor.load()>=firstSolo; }
    bool soloing() const { return monitoringParts() && !mutedMix; }
    // The split editor holds the main transport in place, even when its
    // own loop is paused. Buffers are replaced under the callback lock.
    using Loop=std::shared_ptr<const juce::AudioBuffer<float>>;
    void preview(Loop,bool restart=false);
    void endPreview();
    int previewPosition() const { return loopPosition.load(); }
    double previewRate() const { return streamRate; }
    double monitorRate() const { return std::min(fileRate,streamRate); }
    void percussionHistory(std::vector<stage::PercussionPoint>&,std::int64_t pictureSample) const;
    double analysisMs() const { return costMs.load(); }
    int underruns() const { return shortReads.load(); }
    int outputLatencyMs() const;
    int blockSize() const { return block.load(); }

private:
    using Reader = std::unique_ptr<juce::AudioFormatReader>;
    using Factory = std::function<Reader()>;
    juce::String load(Factory, juce::String, bool);
    void startAudio(double seconds, bool resume);
    void startAnalysis(double seconds);
    void stopWorkers();
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const*, int, int,
                                          const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart(juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

    bool previewing{};
    Loop loop,previousLoop;
    int fadeSamples{},fadeLeft{};
    std::atomic<int> loopPosition{};
    void renderPreview(float* const*,int,int);

    juce::AudioFormatManager formats;
    juce::AudioDeviceManager devices;
    Factory createReader;
    juce::String name, deviceMessage;
    bool demo{}, attached{};
    double fileRate{}, streamRate{48000}, origin{};
    juce::int64 fileLength{}, streamLength{};
    stage::Config config;
    static constexpr int capacity = 16385;
    static constexpr int wetChannels=2*int(stage::percussionBands.size());
    juce::AudioBuffer<float> ring{2+wetChannels, capacity};
    // Zero is the original stereo mix, then the band/ear combinations.
    // Two alternating solo buffers let the previous mask fade into the next.
    static constexpr int firstSolo=1+3*int(stage::percussionBands.size());
    struct SoloBuffer;
    std::array<std::shared_ptr<SoloBuffer>,2> solos;
    std::mutex soloMutex;
    int nextSolo{};
    bool mutedMix{}; // UI thread only
    void prepareSolo(juce::int64 produced);
    void switchMonitor(int mode);
    std::atomic<int> requestedMonitor{};
    int activeMonitor{},rampLeft{};
    static constexpr int monitorModes=firstSolo+2;
    std::array<float,monitorModes> monitorGains{1.f};
    void renderOutput(float* const*,int outputs,int offset,int first,int count);
    juce::AbstractFifo fifo{capacity};
    std::atomic<bool> running{}, primed{}, deviceChanged{}, outputAvailable{};
    std::atomic<juce::int64> consumed{}, resumeSample{};
    std::atomic<double> outputEpoch{std::numeric_limits<double>::quiet_NaN()};
    std::atomic<bool> timestamped{};
    std::atomic<double> hardwareRate{}, costMs{};
    std::atomic<int> latency{}, block{}, shortReads{};
    std::mutex frameMutex;
    std::deque<stage::Frame> frames;
    // Owned by the message thread. Replay recent measurements when a listener
    // changes a display control, including while paused.
    std::deque<stage::Frame> recent;
    uint64_t sceneGeneration{};
    stage::DisplayScene displayScene;
    stage::SceneSettings sceneSettings;
    std::deque<stage::Frame> rendered;
    double sceneAge{};
    juce::int64 viewStart{};
    bool sceneResetPending{};
    bool preparing=false;
    static constexpr double historySeconds = 5.5; // 4 s hold plus signed trim and analysis reserve
    // The owner joins before rebasing the file clock or releasing the readers.
    struct Worker {
        template<class Task> void start(Task task) {
            stop();
            cancelled = false;
            thread = std::thread([this, task=std::move(task)]() mutable { task(cancelled); });
        }
        void stop() {
            cancelled = true;
            if (thread.joinable()) thread.join();
        }
        ~Worker() { stop(); }
        std::atomic<bool> cancelled{};
        std::thread thread;
    };
    mutable std::mutex scanMutex;
    std::shared_ptr<const stage::SongIndex> scanResult;
    std::atomic<int> scanPercent{-1};
    Worker audioWorker, analysisWorker,scanWorker;
};
