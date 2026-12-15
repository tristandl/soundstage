#pragma once
#include "SongParts.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace ink {
inline const juce::Colour background{0xff10161d}, panel{0xff171f28}, line{0xff33414c};
inline const juce::Colour paper{0xffedf2ef}, muted{0xffa1afb8}, mint{0xff9ce5d0};
void text(juce::Graphics&, juce::String, juce::Rectangle<float>, float size,
          juce::Colour, juce::Justification = juce::Justification::centredLeft, bool bold=false);
juce::String frequency(float);
juce::Colour colour(int id);
}

enum class StageView { frequency=1, perspective, levelDepth };
inline const juce::StringArray stageViews{"Frequency plane","Perspective stage","Level & depth"};

struct Mapping {
    stage::DepthWeights weights;
    float depthRange = 1.3f, depthCurve = 0.85f, width = 1.0f, height = 1.0f;
    float minHeight = 5, maxHeight = 58, perspective = .34f;
    float elevation = 35.0f, shadowStrength = .80f;
    float opacityFloor = .16f, dynamicRange = 42, opacityCurve = 1.0f;
    float haze=.85f, referenceDbfs=-10;
    float panSpread=2.f;
    int energyLayer=1, labelMode=1;
    StageView view = StageView::frequency;
    bool frequencyStripe=true,stableParts=true;
    bool peakCentre{}, customHeight{}, fixedReference{};
    bool operator==(const Mapping&) const = default;
};
class Stage final : public juce::Component {
public:
    Mapping mapping;
    PartNames parts;
    SongParts songParts{parts};
    PartMonitor monitor;
    void namesChanged() { labelTracks.clear(); repaint(); }
    stage::Frame frame;
    double songTime{};
    float coverage=.80f, sensitivity=50;
    int selection = 0;
    juce::String following;
    std::optional<stage::Object> pinned;
    std::function<void(int)> onSelect,onAssign;
    PartNames::Match labelFor(const stage::Object& o) const {
        if (mapping.stableParts) return songParts.visible(o.id-1) ? PartNames::Match{o.id-1,1,songParts.named(o.id-1)} : PartNames::Match{};
        return parts.match(o,frame.sample);
    }
    juce::String displayName(const PartNames::Match& match) const {
        if (mapping.stableParts) return songParts.label(match.index);
        return match.confirmed ? parts.name(match.index) : parts.label(match.index);
    }
    juce::String stableStatus;
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    float mappedDepth(const stage::Object&) const;
private:
    std::vector<int> labelTracks;
    std::vector<std::pair<int,juce::Path>> hits;
};
