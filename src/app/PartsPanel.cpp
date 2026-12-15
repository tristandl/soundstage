#include "PartsPanel.h"
#include "PassageTime.h"
#include <cmath>

using namespace juce;
namespace {
constexpr int rowHeight=47;
String sideText(float pan) {
    if (std::abs(pan)<.025f) return "Centre";
    return String(pan<0 ? "L " : "R ")+String(roundToInt(100*std::abs(pan)));
}
String stamp(double s) {
    const int seconds=int(s);
    return String(seconds/60)+":"+String(seconds%60).paddedLeft('0',2);
}
}

struct PartsPanel::Row final : public Component,public SettableTooltipClient {
    PartsPanel& panel;
    const int slot;
    TextButton solo{"Solo"},mute{"Mute"},jump,more{"..."};
    String label,detail;
    bool selected=false,dimmed=false;
    int level=0;
    SongParts::Status status=SongParts::Status::regular;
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
        jump.setButtonText(stamp(model.exampleTime(i,rate)));
        jump.setName("Jump to "+label);
        jump.setTooltip("Jump to the measured example of "+label);
        jump.onClick=[this]{panel.action(Action::jump,slot);};
        more.setName("Edit "+label);
        more.setTooltip("Assign a passage, rename, merge, split, export or hide");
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
        const auto sub=title.translated(0,22).withTrimmedLeft(49);
        if (status==SongParts::Status::assigned) ink::text(g,"Assigned here",sub,12,ink::mint);
        else if (status==SongParts::Status::outside) ink::text(g,"Outside range",sub,12,ink::muted);
        else ink::text(g,detail,sub,12,ink::muted);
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
    for (auto* b:{&undo,&redo,&hidden,&rename,&merge,&split,&assign}) addAndMakeVisible(*b);
    undo.onClick=[this]{action(Action::undo,current);};
    redo.onClick=[this]{action(Action::redo,current);};
    hidden.onClick=[this]{recoverMenu();};
    rename.onClick=[this]{action(Action::rename,current);};
    assign.onClick=[this]{action(Action::assign,current);};
    assign.setTooltip("Move the selected sound to another part for just this passage. You can also right-click a box.");
    merge.setTooltip("Combine two parts throughout the song");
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
    int off=0,merged=0;
    for (int i=0;i<model.size();++i) {
        if (!model.exists(i)) continue;
        if (!model.visible(i)) {++off; continue;}
        std::set<int> full;
        for (const auto& piece:model.pieces(i))
            if (piece.span==SongParts::Span{}) full.insert(piece.key);
        if (full.size()>1) merged+=int(full.size())-1;
        auto& row=rows.emplace_back(std::make_unique<Row>(*this,i,rate));
        content.addAndMakeVisible(*row);
    }
    // Keep split children together without renumbering the other boxes.
    std::stable_sort(rows.begin(),rows.end(),[&](const auto& a,const auto& b){
        return model.source(a->slot)<model.source(b->slot);
    });
    counts=String(model.detections().foundCount())+" detected     "+String(merged)+" merged     "+String(off)+" hidden";
    hidden.setButtonText(off>0 ? "Recover "+String(off) : String("Recover..."));
    hidden.setTooltip("Restore hidden parts or recover an original detection from a merge, rename or split");
    hidden.setEnabled(bool(model.detections().song()));
    undo.setEnabled(model.canUndo()); redo.setEnabled(model.canRedo());
    resized(); viewport.setViewPosition(0,y); repaint();
}
void PartsPanel::update(const std::vector<float>& meters,int selected,int percent,const PartMonitor& monitor,double seconds) {
    const auto& muted=monitor.mutes;
    current=selected;
    if (progress!=percent || mutedCount!=int(muted.size())) {
        progress=percent; mutedCount=int(muted.size()); repaint();
    }
    save.setEnabled(percent==100); all.setVisible(percent==100);
    rename.setEnabled(model.visible(current));
    split.setEnabled(model.visible(current));
    assign.setEnabled(model.visible(current));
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
        const auto status=model.status(row->slot,seconds);
        if (row->level!=level || row->selected!=pick || row->dimmed!=dim || row->status!=status) {
            row->status=status;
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
        : String(rows.size())+(content.getHeight()>viewport.getHeight() ? " in song  (scroll)" : " in song");
    ink::text(g,title,{4,1,float(all.isVisible() ? all.getX()-8 : getWidth()-8),23},14,ink::mint,Justification::centredLeft,true);

    if (progress==100) ink::text(g,counts,{4,27,float(getWidth()-8),18},12,ink::muted);
    if (rows.empty() && progress==100) ink::text(g,model.size()>0 ? "Use Recover to restore parts" : "No matches in this song",
        viewport.getBounds().toFloat(),14,ink::muted,Justification::centred);
}
void PartsPanel::resized() {
    auto r=getLocalBounds();
    auto header=r.removeFromTop(48).withHeight(25);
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
    auto editLine=r.removeFromBottom(28);
    const int width=(editLine.getWidth()-12)*2/9;
    for (auto* button:{&rename,&merge,&split}) {
        button->setBounds(editLine.removeFromLeft(width)); editLine.removeFromLeft(4);
    }
    assign.setBounds(editLine);
    r.removeFromBottom(5);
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
    popup.addItem(6,"Assign here...");
    PopupMenu spans;
    const auto& pieces=model.pieces(i);
    for (int k=0;k<int(pieces.size());++k) {
        const auto& p=pieces[size_t(k)];
        if (p.span==SongParts::Span{}) continue;
        const auto& raw=model.detections();
        for (int j=0;j<raw.size();++j) if (auto* r=raw.passage(j);r && r->key==p.key) {
            spans.addItem(10+k,(p.assigned ? String("Assigned   ") : String{})+passage::stamp(p.span.start)+" - "+(std::isfinite(p.span.end) ? passage::stamp(p.span.end) : "end")+"    "+raw.label(j));
            break;
        }
    }
    if (spans.getNumItems()) popup.addSubMenu("Jump to passage",spans);
    popup.addItem(1,"Rename...");
    popup.addItem(2,"Merge for whole song...",rows.size()>1);
    popup.addItem(3,"Split...");
    popup.addSeparator();
    popup.addItem(5,"Export WAV...");
    popup.addItem(4,"Hide part");
    popup.showMenuAsync(PopupMenu::Options().withTargetComponent(&anchor),
        [safe=SafePointer<PartsPanel>(this),i,revision=generation](int id){
            if (!safe || !id || safe->generation!=revision) return;
            if (id>=10) safe->action(Action::jumpSpan,i,id-10);
            else if (id==6) safe->action(Action::assign,i);
            else if (id==2) {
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
