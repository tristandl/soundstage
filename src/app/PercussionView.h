#pragma once
#include "Stage.h"
#include "Playback.h"

class PercussionView final : public juce::Component {
public:
    explicit PercussionView(Playback&);
    void update(std::int64_t sample);
    void fullMix();
    void resized() override;
    void paint(juce::Graphics&) override;
private:
    void listen(int channel);
    Playback& playback;
    juce::ComboBox band;
    juce::TextButton mix{"Full mix"},left{"Hear left"},right{"Hear right"},sides{"Hear sides"};
    std::vector<stage::PercussionPoint> history;
    std::int64_t picture{};
    double rate{};
    int channel=-1;
};
