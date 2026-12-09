#pragma once
#include "../core/Analysis.h"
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

struct Mapping {
    stage::DepthWeights weights;
    float depthRange = 1.3f, depthCurve = 0.85f, width = 1.0f, height = 1.0f;
    float minHeight = 5, maxHeight = 58, perspective = .34f;
    float elevation = 35.0f, shadowStrength = .80f;
    float opacityFloor = .16f, dynamicRange = 42, opacityCurve = 1.0f;
    float haze=.85f, referenceDbfs=-10;
    int energyLayer=1;
    bool peakCentre{}, perspectiveView{}, customHeight{}, fixedReference{};
    bool operator==(const Mapping&) const = default;
};
class Stage final : public juce::Component {
public:
    Mapping mapping;
    stage::Frame frame;
    float sensitivity=50;
    int selection = 0;
    std::optional<stage::Object> pinned;
    std::function<void(int)> onSelect;
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    float mappedDepth(const stage::Object&) const;
private:
    std::vector<std::pair<int,juce::Rectangle<float>>> hits;
};
