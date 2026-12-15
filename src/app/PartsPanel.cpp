#include "PartsPanel.h"
#include <cmath>

using namespace juce;
namespace {
constexpr int rowHeight=50;
String sideText(float pan) {
    if (std::abs(pan)<.025f) return "Centre";
    return String(pan<0 ? "L " : "R ")+String(roundToInt(100*std::abs(pan)));
}
String stamp(double s) {
    const int seconds=int(s);
    return String(seconds/60)+":"+String(seconds%60).paddedLeft('0',2);
}
class SplitEditor final : public Component {
public:
    using Axis=SongParts::Axis;
    SplitEditor(const SongParts& model,int slot,std::function<void(Axis,float)> fn)
        : frequency(model.cuts(slot,Axis::frequency)),pan(model.cuts(slot,Axis::pan)),commit(std::move(fn)) {
        title="Split "+model.name(slot);
        for (auto* child : std::initializer_list<Component*>{&mode,&boundary,&cancel,&apply}) addAndMakeVisible(*child);
        mode.addItem("Frequency",1); mode.addItem("Stereo position",2);
        mode.setItemEnabled(1,bool(frequency)); mode.setItemEnabled(2,bool(pan));
        mode.setScrollWheelEnabled(false);
        mode.setSelectedId(frequency ? 1 : 2,dontSendNotification);
        mode.onChange=[this]{setAxis();};
        boundary.setTextBoxStyle(Slider::NoTextBox,false,0,0);
        boundary.setScrollWheelEnabled(false);
        boundary.setName("Split point");
        boundary.onValueChange=[this]{repaint();};
        cancel.onClick=[this]{close();};
        apply.onClick=[this]{commit(axis(),float(boundary.getValue())); close();};
        setAxis(); setSize(396,232);
    }
    void paint(Graphics& g) override {
        ink::text(g,title,{18,10,360,27},18,ink::paper,Justification::centredLeft,true);
        ink::text(g,"Divide by",{18,45,87,30},14,ink::muted);
        const auto value=float(boundary.getValue());
        const bool hz=axis()==Axis::frequency;
        const auto frequencyText=[](float v){return String(roundToInt(v))+" Hz";};
        const auto panText=[](float v) {
            return String(roundToInt(std::abs(v)*1000)/10.,1)+"% "+(v<0?"left":"right");
        };
        ink::text(g,hz ? "Low" : "Left",{20,85,95,24},14,ink::muted);
        ink::text(g,hz ? frequencyText(value) : panText(value),{113,85,170,24},16,ink::mint,Justification::centred,true);
        ink::text(g,hz ? "High" : "Right",{285,85,90,24},14,ink::muted,Justification::centredRight);
        ink::text(g,"Each side gets a separate box, name and solo.",{18,147,368,24},14,ink::paper);
    }
    void resized() override {
        mode.setBounds(105,45,270,30); boundary.setBounds(12,108,372,34);
        cancel.setBounds(179,184,85,31); apply.setBounds(270,184,106,31);
    }
private:
    std::optional<SongParts::Cut> frequency,pan;
    std::function<void(Axis,float)> commit;
    String title;
    ComboBox mode;
    Slider boundary;
    TextButton apply{"Split part"},cancel{"Cancel"};
    Axis axis() const { return mode.getSelectedId()==1 ? Axis::frequency : Axis::pan; }
    void setAxis() {
        auto cut=axis()==Axis::frequency ? frequency : pan;
        if (!cut) return;
        boundary.setRange(cut->low,cut->high);
        boundary.setSkewFactorFromMidPoint(cut->mid);
        boundary.setValue(cut->mid,dontSendNotification);
        repaint();
    }
    void close() { if (auto* w=findParentComponentOfClass<DialogWindow>()) w->exitModalState(); }
};
}

struct PartsPanel::Row final : public Component,public SettableTooltipClient {
    PartsPanel& panel;
    const int slot;
    TextButton solo{"Solo"},mute{"Mute"},jump,more{"..."};
    String label,detail;
    bool selected=false,dimmed=false;
    int level=0;
    Row(PartsPanel& owner,int i,double rate):panel(owner),slot(i) {
        auto& model=panel.model;
        const auto* r=model.passage(i);
        auto o=model.example(i).value_or(r->passage);
        label=model.label(i);
        detail=sideText(o.pan)+"   "+ink::frequency(o.centreHz);
        setTooltip("Click to pin "+label+". Double-click to rename.");
        setMouseCursor(MouseCursor::PointingHandCursor);
        for (auto* button:{&solo,&mute,&jump,&more}) addAndMakeVisible(*button);
        mute.setName("Mute "+label);
        mute.setColour(TextButton::buttonOnColourId,Colour(0xfff29689));
        mute.setColour(TextButton::textColourOnId,ink::background);
        mute.setTooltip("Remove this sound from the mix. Click again to unmute.");
        mute.onClick=[this]{panel.action(Action::mute,slot);};
        solo.setName("Solo "+label);
        solo.setColour(TextButton::buttonOnColourId,Colour(0xffedbd79));
        solo.setColour(TextButton::textColourOnId,ink::background);
        solo.setTooltip("Add to the solo group or remove from it.");
        solo.onClick=[this]{panel.action(Action::solo,slot);};
        jump.setButtonText(stamp(r->sample/rate));
        jump.setName("Jump to "+label);
        jump.setTooltip("Jump to the measured example of "+label);
        jump.onClick=[this]{panel.action(Action::jump,slot);};
        more.setName("Edit "+label);
        more.setTooltip("Rename, merge, split, export or hide");
        more.onClick=[this]{panel.menu(slot,more);};
    }
    void resized() override {
        auto r=getLocalBounds().reduced(3,10);
        more.setBounds(r.removeFromRight(24)); r.removeFromRight(3);
        solo.setBounds(r.removeFromRight(42)); r.removeFromRight(3);
        mute.setBounds(r.removeFromRight(44));
        jump.setBounds(15,25,44,21);
    }
    void paint(Graphics& g) override {
        const auto color=dimmed ? juce::Colour(0xff909da6) : ink::colour(slot+1);
        auto b=getLocalBounds().toFloat().reduced(0,1);
        if (selected || isMouseOver(true)) {
            g.setColour(selected ? color.withAlpha(.14f) : ink::line.withAlpha(.42f));
            g.fillRoundedRectangle(b,5);
        }
        g.setColour(color.withAlpha(.23f));
        g.fillRoundedRectangle(5,10,4,30,2);
        if (level>0) {
            g.setColour(color);
            g.fillRoundedRectangle(5.f,40.f-level,4.f,float(level),1.8f);
        }
        auto title=Rectangle<float>(15,3,float(mute.getX()-18),21);
        ink::text(g,label,title,14,selected || dimmed ? color : ink::paper,Justification::centredLeft,true);
        ink::text(g,detail,title.translated(0,22).withTrimmedLeft(49),12,ink::muted);
        g.setColour(ink::line.withAlpha(.6f)); g.drawHorizontalLine(getHeight()-1,3,float(getWidth()-4));
    }
    void mouseEnter(const MouseEvent&) override {repaint();}
    void mouseExit(const MouseEvent&) override {repaint();}
    void mouseDown(const MouseEvent& e) override {
        if (e.mods.isPopupMenu()) panel.menu(slot,*this);
        else panel.action(e.getNumberOfClicks()>1 ? Action::rename : Action::select,slot);
    }
};

PartsPanel::PartsPanel(SongParts& parts):model(parts) {
    addAndMakeVisible(viewport);
    viewport.setViewedComponent(&content,false);
    viewport.setScrollBarsShown(true,false);
    viewport.setScrollBarThickness(6);
    viewport.setScrollOnDragMode(Viewport::ScrollOnDragMode::never);
    addAndMakeVisible(all);
    all.setClickingTogglesState(true);
    all.setColour(TextButton::buttonOnColourId,ink::mint);
    all.setColour(TextButton::textColourOnId,ink::background);
    all.setTooltip("Show every part. Outlines mark positions without a current match.");
    addAndMakeVisible(save);
    save.setTooltip("Export audio or save and load part edits");
    save.onClick=[this]{saveMenu();};
    for (auto* b:{&undo,&redo,&hidden,&rename,&merge,&split}) addAndMakeVisible(*b);
    undo.onClick=[this]{action(Action::undo,current);};
    redo.onClick=[this]{action(Action::redo,current);};
    hidden.onClick=[this]{recoverMenu();};
    rename.onClick=[this]{action(Action::rename,current);};
    merge.onClick=[this]{chooseOther(merge);};
    split.onClick=[this]{action(Action::split,current);};
}
PartsPanel::~PartsPanel()=default;
void PartsPanel::action(Action a,int i,int other) { if (onAction) onAction(a,i,other); }
void PartsPanel::rebuild(double rate) {
    sampleRate=rate;
    ++generation;
    const auto y=viewport.getViewPositionY();
    rows.clear();
    int off=0;
    for (int i=0;i<model.size();++i) {
        if (!model.exists(i)) continue;
        if (!model.visible(i)) {++off; continue;}
        auto& row=rows.emplace_back(std::make_unique<Row>(*this,i,rate));
        content.addAndMakeVisible(*row);
    }
    // Keep split children together without renumbering the other boxes.
    std::stable_sort(rows.begin(),rows.end(),[&](const auto& a,const auto& b){
        return model.source(a->slot)<model.source(b->slot);
    });
    hidden.setButtonText(off>0 ? "Recover "+String(off) : String("Recover..."));
    hidden.setTooltip("Restore hidden parts or recover an original detection from a merge, rename or split");
    hidden.setEnabled(bool(model.detections().song()));
    undo.setEnabled(model.canUndo()); redo.setEnabled(model.canRedo());
    resized(); viewport.setViewPosition(0,y); repaint();
}
void PartsPanel::update(const std::vector<float>& meters,int selected,int percent,const PartMonitor& monitor) {
    const auto& muted=monitor.mutes;
    current=selected;
    if (progress!=percent || mutedCount!=int(muted.size())) {
        progress=percent; mutedCount=int(muted.size()); repaint();
    }
    save.setEnabled(percent==100); all.setVisible(percent==100);
    rename.setEnabled(model.visible(current));
    split.setEnabled(model.visible(current));
    merge.setEnabled(model.visible(current) && rows.size()>1);
    for (auto& row:rows) {
        const bool pick=row->slot==current;
        const bool dim=monitor.dimmed(row->slot);
        const bool audition=monitor.solos.contains(row->slot);
        row->mute.setToggleState(muted.contains(row->slot),dontSendNotification);
        if (row->solo.getToggleState()!=audition) {
            row->solo.setToggleState(audition,dontSendNotification);
            row->solo.setButtonText(audition ? "Off" : "Solo");
        }
        const int level=row->slot<int(meters.size()) ? roundToInt(30*meters[size_t(row->slot)]) : 0;
        if (row->level!=level || row->selected!=pick || row->dimmed!=dim) {
            row->dimmed=dim;
            row->level=level; row->selected=pick; row->repaint();
        }
    }
}
void PartsPanel::reveal(int slot) {
    for (auto& row:rows) if (row->slot==slot) {
        const int y=viewport.getViewPositionY();
        if (row->getY()<y || row->getBottom()>y+viewport.getHeight())
            viewport.setViewPosition(0,std::max(0,row->getY()-viewport.getHeight()/2));
    }
}
void PartsPanel::paint(Graphics& g) {
    const String title=progress<0 ? "Scan unavailable" : progress<100 ? "Scanning "+String(progress)+"%"
        : String(rows.size())+" in song";
    ink::text(g,title,{4,1,float(getWidth()-8),23},14,ink::mint,Justification::centredLeft,true);

    if (rows.empty() && progress==100) ink::text(g,model.size()>0 ? "Use Recover to restore parts" : "No matches in this song",
        viewport.getBounds().toFloat(),14,ink::muted,Justification::centred);
}
void PartsPanel::resized() {
    auto r=getLocalBounds();
    auto header=r.removeFromTop(30).withHeight(25);
    save.setBounds(header.removeFromRight(66)); header.removeFromRight(5);
    all.setBounds(header.removeFromRight(76));
    all.setVisible(progress==100);
    auto buttons=[&](TextButton& a,TextButton& b,TextButton& c) {
        auto line=r.removeFromBottom(28);
        const int width=(line.getWidth()-8)/3;
        a.setBounds(line.removeFromLeft(width)); line.removeFromLeft(4);
        b.setBounds(line.removeFromLeft(width)); line.removeFromLeft(4); c.setBounds(line);
        r.removeFromBottom(5);
    };
    buttons(undo,redo,hidden);
    buttons(rename,merge,split);
    viewport.setBounds(r);
    content.setSize(std::max(1,r.getWidth()-8),rowHeight*int(rows.size()));
    int y=0;
    for (auto& row:rows) { row->setBounds(0,y,content.getWidth(),rowHeight); y+=rowHeight; }
}
void PartsPanel::saveMenu() {
    PopupMenu popup;
    popup.addSectionHeader("Stereo WAV files");
    popup.addItem(1,model.visible(current) ? "Export "+model.name(current)+"..." : "Export selected part...",model.visible(current));
    popup.addItem(2,"Export all "+String(rows.size())+" parts...",!rows.empty());
    if (mutedCount>0) popup.addItem(3,"Export mix with mutes...");
    popup.addSeparator();
    popup.addItem(4,"Save part edits...");
    popup.addItem(5,"Load part edits...");
    popup.showMenuAsync(PopupMenu::Options().withTargetComponent(&save),
        [safe=SafePointer<PartsPanel>(this),slot=current,revision=generation](int id){
            if (!safe || !id || safe->generation!=revision) return;
            constexpr Action actions[]{Action::exportOne,Action::exportAll,Action::exportMix,Action::saveEdits,Action::loadEdits};
            safe->action(actions[id-1],slot);
        });
}
void PartsPanel::menu(int i,Component& anchor) {
    PopupMenu popup;
    popup.addSectionHeader(model.label(i));
    popup.addItem(1,"Rename...");
    popup.addItem(2,"Merge into...",rows.size()>1);
    popup.addItem(3,"Split...");
    popup.addSeparator();
    popup.addItem(5,"Export WAV...");
    popup.addItem(4,"Hide part");
    popup.showMenuAsync(PopupMenu::Options().withTargetComponent(&anchor),
        [safe=SafePointer<PartsPanel>(this),i,revision=generation](int id){
            if (!safe || !id || safe->generation!=revision) return;
            if (id==2) {
                safe->current=i;
                safe->chooseOther(*safe);
            } else safe->action(id==1 ? Action::rename : id==3 ? Action::split : id==5 ? Action::exportOne : Action::hide,i);
        });
}
void PartsPanel::recoverMenu() {
    PopupMenu popup;
    const auto& raw=model.detections();
    if (model.size()>model.count()) {
        bool first=true;
        for (int i=0;i<model.size();++i) if (model.exists(i) && !model.visible(i)) {
            if (first) popup.addSectionHeader("Unhide");
            first=false;
            popup.addItem(i+1,model.label(i));
        }
    }
    popup.addSectionHeader("Recover original detection");
    for (int j=0;j<raw.size();++j) if (const auto* r=raw.passage(j)) {
        const auto owners=model.owners(j);
        StringArray names;
        for (int i:owners) names.add(model.name(i));
        const bool unedited=owners.size()==1 && model.visible(owners[0]) && !model.named(owners[0]) &&
            model.target(owners[0]).masks.size()==1;
        const auto location=names.isEmpty() || unedited ? String{} : "   in   "+names.joinIntoString(", ");
        popup.addItem(model.size()+j+1,raw.name(j)+"   "+ink::frequency(r->passage.centreHz)+location);
    }
    // The scan may contain low notes that never won a name or passed the
    // discovery threshold. Offer those separately from the normal results.
    if (auto index=raw.song()) {
        PopupMenu bass,other;
        const int offset=model.size()+raw.size()+1;
        for (int j=0;j<int(index->regions.size());++j) {
            const auto& r=index->regions[size_t(j)];
            if (std::any_of(raw.findings().begin(),raw.findings().end(),[&](auto& f){
                return f.region>=0 && index->regions[size_t(f.region)].key==r.key;
            })) continue;
            const auto note=r.texture==stage::Texture::bassNote;
            const auto title=(note ? String("Bass?   ") : String{})+ink::frequency(r.passage.centreHz)
                            +"   "+sideText(r.passage.pan)+"   "+stamp(r.sample/sampleRate);
            (note || r.passage.centreHz<180 ? bass : other).addItem(offset+j,title);
        }
        if (bass.getNumItems()>0) popup.addSubMenu("Other bass and low sounds",bass);
        if (other.getNumItems()>0) popup.addSubMenu("Other scanned sounds",other);
    }
    popup.showMenuAsync(PopupMenu::Options().withTargetComponent(&hidden),
        [safe=SafePointer<PartsPanel>(this),revision=generation](int id) {
            if (!safe || !id || safe->generation!=revision) return;
            const int offset=id-1-safe->model.size();
            if (offset<0) safe->action(Action::restore,-1,id-1);
            else if (offset<safe->model.detections().size()) safe->action(Action::recover,-1,offset);
            else safe->action(Action::addRegion,-1,offset-safe->model.detections().size());
        });
}
void PartsPanel::chooseOther(Component& anchor) {
    PopupMenu popup;
    popup.addSectionHeader("Merge "+model.label(current)+" into");
    for (int i=0;i<model.size();++i) {
        if (!model.visible(i) || i==current) continue;
        popup.addItem(i+1,model.label(i));
    }
    popup.showMenuAsync(PopupMenu::Options().withTargetComponent(&anchor),
        [safe=SafePointer<PartsPanel>(this),from=current,revision=generation](int id){
            if (safe && id && revision==safe->generation)
                safe->action(Action::merge,from,id-1);
        });
}
void PartsPanel::splitDialog(Component& owner,const SongParts& parts,int slot,std::function<void(SongParts::Axis,float)> commit) {
    if (!parts.cuts(slot,SongParts::Axis::frequency) && !parts.cuts(slot,SongParts::Axis::pan)) {
        AlertWindow::showMessageBoxAsync(AlertWindow::InfoIcon,"No clear split",
            "This example has too little frequency or stereo separation to divide it.");
        return;
    }
    DialogWindow::LaunchOptions window;
    window.dialogTitle="Split part"; window.dialogBackgroundColour=ink::panel;
    window.content.setOwned(new SplitEditor(parts,slot,std::move(commit)));
    window.componentToCentreAround=&owner; window.useNativeTitleBar=true; window.resizable=false;
    window.launchAsync();
}
