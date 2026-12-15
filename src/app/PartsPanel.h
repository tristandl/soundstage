#pragma once
#include "Stage.h"

// The list order depends only on the song and explicit edits. Playback
// changes the meter and selection, never the position of a row.
class PartsPanel final : public juce::Component {
public:
    enum class Action { select, jump, solo, rename, merge, split, hide, restore, undo, redo };
    std::function<void(Action,int,int)> onAction;
    explicit PartsPanel(SongParts&);
    ~PartsPanel() override;
    void rebuild(double rate);
    void update(const std::vector<float>&,int selected,int solo,int progress);
    void reveal(int slot);
    void resized() override;
    void paint(juce::Graphics&) override;
    static void splitDialog(juce::Component&,const SongParts&,int,
                            std::function<void(SongParts::Axis,float)>);
private:
    struct Row;
    SongParts& model;
    juce::Component content;
    juce::Viewport viewport;
    std::vector<std::unique_ptr<Row>> rows;
    juce::TextButton undo{"Undo"},redo{"Redo"},hidden{"Hidden"},rename{"Name..."},merge{"Merge..."},split{"Split..."};
    int current=-1,progress=0;
    int generation{};
    void action(Action,int slot,int other=-1);
    void menu(int slot,juce::Component& anchor);
    void chooseOther(bool restore,juce::Component& anchor);
};
