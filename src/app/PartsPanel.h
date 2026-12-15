#pragma once
#include "Stage.h"

class Playback;

// The list order depends only on the song and explicit edits. Playback
// changes the meter and selection, never the position of a row.
class PartsPanel final : public juce::Component {
public:
    enum class Action { select, jump, jumpSpan, solo, mute, recover, addRegion, exportOne, exportAll, exportMix, saveEdits, loadEdits, rename, merge, assign, split, hide, restore, undo, redo };
    std::function<void(Action,int,int)> onAction;
    explicit PartsPanel(SongParts&);
    ~PartsPanel() override;
    void rebuild(double rate);
    void update(const std::vector<float>&,int selected,int progress,const PartMonitor&,double seconds);
    void reveal(int slot);
    bool showingAll() const { return all.getToggleState(); }
    void resized() override;
    void paint(juce::Graphics&) override;
    static void assignDialog(juce::Component&,Playback&,const SongParts&,int,
                             std::function<void(int,SongParts::Span,juce::String)>);
    static void splitDialog(juce::Component&,Playback&,const SongParts&,int,
                            std::function<void(SongParts::Axis,float,SongParts::Timing)>);
private:
    struct Row;
    SongParts& model;
    juce::Component content;
    juce::Viewport viewport;
    std::vector<std::unique_ptr<Row>> rows;
    juce::TextButton undo{"Undo"},redo{"Redo"},hidden{"Recover..."},rename{"Name..."},merge{"Merge..."},split{"Split..."};
    juce::TextButton assign{"Assign here..."};
    juce::String counts;
    juce::TextButton save{"Save..."},all{"Show all"};
    int current=-1,progress=0,mutedCount=0;
    void saveMenu();
    int generation{};
    double sampleRate{};
    void action(Action,int slot,int other=-1);
    void menu(int slot,juce::Component& anchor);
    void chooseOther(juce::Component& anchor);
    void recoverMenu();
};
