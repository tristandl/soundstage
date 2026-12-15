#pragma once
#include "SongParts.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <map>

// A short excerpt of the actual solo, including the same note guidance and
// stereo weights as playback. No changes to the layout or main transport.
struct SplitPreview {
    using Buffer=juce::AudioBuffer<float>;
    using Audio=std::shared_ptr<const Buffer>;
    using Target=stage::SpectralSolo::Target;
    using Axis=SongParts::Axis;
    struct Profile {
        // One column per FFT frequency or stereo position. Retain short
        // envelopes to tell whether the two sides rise and fall together.
        static constexpr int frames=40;
        using Envelope=std::array<float,frames>;
        struct Column { Envelope energy{}; float power{}; };
        std::map<float,Column> columns;
        float binWidth{};
        void add(float position,float power,int frame);
        struct Suggestion {
            float point{},score{},low{},high{};
            bool clear() const { return score>.25f; }
        };
        Suggestion suggest(Axis,SongParts::Cut limits) const;
    };
    struct Pair {
        Audio a,b;
        double powerA{},powerB{};
        bool audible() const;
    };
    double rate{},start{};
    Buffer input;
    Audio original;
    Profile frequency,pan;
    static constexpr double seconds=4;
    static std::shared_ptr<SplitPreview> load(std::unique_ptr<juce::AudioFormatReader>,
                                             double deviceRate,double start,const Target&);
    static stage::TimingResult learn(juce::AudioFormatReader&,const Target&,
                                     const std::function<bool(int)>& progress);
    Pair render(const SongParts::Targets&) const;
private:
    Audio solo(const Target&,Profile* hz=nullptr,Profile* stereo=nullptr) const;
};
