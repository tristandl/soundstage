#include "Playback.h"
#include "PartFiles.h"
#include "PartsPanel.h"
#include "PartNameEditor.h"
#include "PercussionView.h"
#include "Stage.h"
#include "StableParts.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace {
using namespace juce;
String timecode(double seconds) {
    auto ticks=std::max(0,int(std::floor(seconds*10)));
    return String(ticks/600)+":"+String((ticks/10)%60).paddedLeft('0',2)+"."+String(ticks%10);
}

const StringArray trackingModes{"Stable parts","Live tracking"};

class Theme final : public LookAndFeel_V4 {
public:
    Theme() {
        setColour(ResizableWindow::backgroundColourId,ink::background);
        setColour(TextButton::buttonColourId,Colour(0xff24333c));
        setColour(TextButton::textColourOffId,ink::paper);
        setColour(ComboBox::backgroundColourId,ink::panel);
        setColour(ComboBox::outlineColourId,ink::line);
        setColour(Slider::thumbColourId,ink::mint);
        setColour(Slider::trackColourId,ink::mint);
        setColour(Slider::backgroundColourId,ink::line);
        setColour(Slider::textBoxOutlineColourId,Colours::transparentBlack);
        setColour(PopupMenu::backgroundColourId,ink::panel);
        setColour(PopupMenu::textColourId,ink::paper);
        setColour(PopupMenu::highlightedBackgroundColourId,Colour(0xff395157));
        setColour(ScrollBar::thumbColourId,ink::line);
    }
    void drawButtonBackground(Graphics& g,Button& b,const Colour& c,bool over,bool down) override {
        auto r=b.getLocalBounds().toFloat().reduced(.5f);
        g.setColour(down?c.brighter(.22f):over?c.brighter(.10f):c);
        g.fillRoundedRectangle(r,5);
        g.setColour(ink::line); g.drawRoundedRectangle(r,5,1);
    }
};
class Controls final : public Component {
public:
    Controls(Stage& stage,stage::Config& c,stage::SceneSettings& scene,Slider& sensitivityDial,float& trimMs,std::function<void()> apply)
        : mapping(stage.mapping),parts(stage.parts),cfg(c),sensitivity(sensitivityDial),reanalyse(std::move(apply)) {
        auto& m=mapping;
        section("Object stability");
        choice("Bar positions",trackingModes,1,[this](int id) { mapping.stableParts=id==1; });
        slider("Hold time (s)",scene.holdSeconds,.25,4,.05);
        slider("Motion smoothing (s)",scene.motionSeconds,.04,1.5,.01);
        sliders.back()->setTooltip("Smooths changes in pan, frequency, depth and the stereo energy layer.");
        section("Stage view");
        choice("Depth view",stageViews,1,[this](int id) {
            mapping.view=static_cast<StageView>(id);
            refreshControls();
        });
        choice("Frequency colour",{"Stripe on each part","Part colours only"},1,
               [this](int id){mapping.frequencyStripe=id==1;});
        slider("Pan spread",m.panSpread,1,4,.05);
        sliders.back()->setTooltip("1 shows measured balance. Higher values spread the image towards the sides. Centre and hard pan stay fixed.");
        slider("Depth haze",m.haze,0,1);
        choice("Stereo energy layer",{"Off","Under bars","Energy only"},2,[this](int id){mapping.energyLayer=id-1;});
        section("Instrument labels");
        choice("Box labels",{"Suggestions","Part numbers","Off"},1,[this](int id) {
            mapping.labelMode=id; refreshControls();
        });
        candidates.setName("Edit parts in this mix"); candidates.setSize(250,26);
        candidates.onClick=[this]{if (onEditParts) onEditParts();};
        rows.push_back({"Parts in this mix",&candidates});
        addAndMakeVisible(candidates);
        section("Playback sync");
        slider("Picture advance (ms)",trimMs,-500,500,5);
        sliders.back()->setTooltip("Positive values show the picture earlier. Negative values delay it.");
        section("Loudness");
        choice("Level reference",{"Loudest active object","Fixed RMS level"},1,[this](int id) {
            mapping.fixedReference=id==2;
            refreshControls();
        });
        choices.back()->setComponentID("Opacityreference"); // preserve the preset key
        slider("Reference level (dBFS)",m.referenceDbfs,-60,0,1);
        slider("Opacity floor",m.opacityFloor,.01f,.8f);
        slider("Dynamic range (dB)",m.dynamicRange,12,80,1);
        slider("Opacity curve",m.opacityCurve,.25f,3);
        section("Perspective camera");
        slider("Camera elevation (deg)",m.elevation,8,65,1);
        slider("Floor shadow strength",m.shadowStrength,0,1);
        slider("Perspective",m.perspective,.05f,.65f);
        section("Depth cues");
        slider("Reflected energy",m.weights.reflection,0,2);
        slider("Delayed energy",m.weights.delay,0,2);
        slider("Relative level",m.weights.level,0,2);
        slider("Low-frequency loss",m.weights.lowLoss,0,2);
        slider("High-frequency loss",m.weights.highLoss,0,2);
        slider("Depth range",m.depthRange,.1f,3);
        slider("Depth curve",m.depthCurve,.25f,3);
        section("Object geometry");
        slider("Stereo extent",m.width,.25f,2);
        choice("Bar height",{"Measured energy interval","Custom height mapping"},1,[this](int id) {
            mapping.customHeight=id==2;
            refreshControls();
        });
        slider("Bandwidth scale",m.height,.1f,3);
        slider("Minimum height",m.minHeight,2,16,1);
        slider("Maximum height",m.maxHeight,16,100,1);

        choice("Frequency centre",{"Weighted centre","Dominant bin"},1,[this](int id){mapping.peakCentre=id==2;});
        section("Analysis");
        choice("Lookahead",{"Instant  /  0 ms","Responsive  /  100 ms","Standard  /  200 ms",
               "Extended  /  500 ms","Deep  /  1000 ms"},3,[this](int id){cfg.lookaheadMs=budgets[id-1]; reanalyse();});
        choice("FFT window",{"1024 samples","2048 samples","4096 samples"},2,
               [this](int id){cfg.fftSize=1<<(id+9); reanalyse();});
        slider("Energy percentiles",c.coverage,.5f,.98f,.02f,true);
        slider("Grouping scale",c.grouping,.5f,2,.05f,true);
        setSize(265,1);
        refreshControls();
    }
    std::function<void()> onEditParts;
    void updatePartCount() { candidates.setButtonText("Edit "+String(parts.nameCount())+" names..."); }
    void selectPositions(int id) {
        for (auto& v:choices) if (v->getComponentID()=="Barpositions") v->setSelectedId(id,sendNotificationSync);
    }
    void selectView(int id) {
        for (auto& v : choices) if (v->getComponentID()=="Depthview") v->setSelectedId(id,sendNotificationSync);
    }
    var preset() const {
        auto* obj=new DynamicObject;
        obj->setProperty("Parts",parts.save());
        obj->setProperty("Sensitivity",sensitivity.getValue());
        for (auto& v : sliders) obj->setProperty(v->getComponentID(),v->getValue());
        for (auto& v : choices) obj->setProperty(v->getComponentID(),v->getSelectedId());
        return var(obj);
    }
    bool restore(const var& data) {
        auto* obj=data.getDynamicObject();
        if (!obj) return false;
        bool any=false;
        if (obj->hasProperty("Parts") || obj->hasProperty("InstrumentCandidates")) {
            if (!parts.restore(obj->getProperty("Parts"),obj->getProperty("InstrumentCandidates"))) return false;
            updatePartCount(); any=true;
        }
        if (obj->hasProperty("Sensitivity")) {
            auto value=obj->getProperty("Sensitivity");
            if ((value.isInt() || value.isInt64() || value.isDouble()) && std::isfinite(double(value))) {
                sensitivity.setValue(double(value),sendNotificationSync); any=true;
            }
        }
        // Earlier presets expressed floor rise as a multiplier instead of degrees.
        if (!obj->hasProperty("Cameraelevationdeg") && obj->hasProperty("Viewingangle")) {
            const double legacy=double(obj->getProperty("Viewingangle"));
            if (std::isfinite(legacy)) {
                for (auto& v : sliders) if (v->getComponentID()=="Cameraelevationdeg")
                    v->setValue(radiansToDegrees(std::atan(.4*legacy/.85)),sendNotificationSync);
                any=true;
            }
        }
        for (auto& v : sliders) if (obj->hasProperty(v->getComponentID())) {
            auto value=obj->getProperty(v->getComponentID());
            if (!(value.isDouble() || value.isInt() || value.isInt64()) || !std::isfinite(double(value))) continue;
            v->setValue(double(value),sendNotificationSync); any=true;
        }
        const bool legacyView=!obj->hasProperty("Depthview")
            && (obj->hasProperty("Cameraelevationdeg") || obj->hasProperty("Viewingangle"));
        for (auto& v : choices) {
            if (legacyView && v->getComponentID()=="Depthview") v->setSelectedId(2,sendNotificationSync);
            if (!obj->hasProperty("Barheight") && v->getComponentID()=="Barheight" && obj->hasProperty("Bandwidthscale"))
                v->setSelectedId(mapping.height!=1 || mapping.minHeight!=5 || mapping.maxHeight!=58 ? 2 : 1,sendNotificationSync);
            if (!obj->hasProperty(v->getComponentID())) continue;
            int id=int(obj->getProperty(v->getComponentID()));
            if (id<1 || id>v->getNumItems()) continue;
            v->setSelectedId(id,sendNotificationSync); any=true;
        }
        if (any) reanalyse();
        return any;
    }
    void paint(Graphics& g) override {
        for (const auto& row : rows) {
            if (row.y<0) continue;
            if (row.input) ink::text(g,row.name,{5,float(row.y),float(getWidth()-10),18},13,ink::paper);
            else ink::text(g,row.name,{5,float(row.y),float(getWidth()-10),26},15,ink::mint,Justification::centredLeft,true);
        }
    }
    void resized() override {
        for (auto* child : getChildren()) child->setSize(getWidth()-10,child->getHeight());
    }
private:
    struct Row { String name; Component* input{}; int y=-1; };
    bool relevant(const Row& row) const {
        if (!row.input) return row.name!="Perspective camera" || mapping.view==StageView::perspective;
        const auto id=row.input->getComponentID();
        if (id=="Bandwidthscale" || id=="Minimumheight" || id=="Maximumheight") return mapping.customHeight;
        if (id=="Cameraelevationdeg" || id=="Floorshadowstrength" || id=="Perspective") return mapping.view==StageView::perspective;
        if (id=="Stereoenergylayer") return mapping.view==StageView::frequency;
        if (row.input==&candidates) return mapping.labelMode==1;
        if (id=="Stereoextent" || id=="Panspread") return mapping.view!=StageView::levelDepth;
        if (id=="ReferenceleveldBFS") return mapping.fixedReference;
        return true;
    }
    void refreshControls() {
        updatePartCount();
        int top=2;
        for (auto& row : rows) {
            const bool visible=relevant(row);
            if (row.input) row.input->setVisible(visible);
            row.y=visible ? top : -1;
            if (!visible) continue;
            if (row.input) {
                row.input->setTopLeftPosition(5,top+17);
                top+=17+row.input->getHeight()+8;
            } else top+=31;
        }
        setSize(getWidth(),top+8);
        repaint();
    }
    void section(String s) { rows.push_back({s}); }
    void slider(String s,float& value,double lo,double hi,double interval=.01,bool dsp=false) {
        auto v=std::make_unique<Slider>();
        v->setName(s); v->setComponentID(s.retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"));
        v->setScrollWheelEnabled(false); v->setSliderStyle(Slider::LinearHorizontal); v->setTextBoxStyle(Slider::TextBoxRight,false,44,19);
        v->setRange(lo,hi,interval); v->setValue(value,dontSendNotification);
        auto* ptr=v.get();
        v->onValueChange=[this,ptr,&value,dsp]{
            value=float(ptr->getValue());
            if (dsp && !ptr->isMouseButtonDown(true)) reanalyse();
        };
        if (dsp) v->onDragEnd=reanalyse;
        v->setSize(250,23); rows.push_back({s,v.get()}); addAndMakeVisible(*v); sliders.push_back(std::move(v));
    }
    void choice(String name,const StringArray& options,int id,std::function<void(int)> change) {
        auto v=std::make_unique<ComboBox>(); auto* ptr=v.get();
        v->setName(name); v->setComponentID(name.removeCharacters(" "));
        v->setScrollWheelEnabled(false); v->addItemList(options,1); v->setSelectedId(id,dontSendNotification);
        v->onChange=[ptr,change]{change(ptr->getSelectedId());};
        v->setSize(250,26); rows.push_back({name,v.get()}); addAndMakeVisible(*v); choices.push_back(std::move(v));
    }
    const std::array<int,5> budgets{0,100,200,500,1000};
    TextButton candidates;
    Mapping& mapping; PartNames& parts; stage::Config& cfg; Slider& sensitivity;
    std::function<void()> reanalyse;
    std::vector<std::unique_ptr<Slider>> sliders;
    std::vector<std::unique_ptr<ComboBox>> choices;
    std::vector<Row> rows;
};

class MainView final : public Component,private Timer,public FileDragAndDropTarget {
public:
    explicit MainView(const File& initial) : controls(stage,config,sceneSettings,sensitivity,trimMs,[this]{
            if (!loadingPreset && player.configure(config)) clearSelection();
        }) {
        setLookAndFeel(&theme); setWantsKeyboardFocus(true);
        for (auto* b : std::array<TextButton*,8>{&open,&play,&restart,&tab,&save,&recall,&reset,&reference})
            addAndMakeVisible(*b);
        addAndMakeVisible(solo);
        solo.setTooltip("Solo the selected part or clear all solos and mutes.");
        solo.setColour(TextButton::buttonOnColourId,Colour(0xffedbd79));
        solo.setColour(TextButton::textColourOnId,ink::background);
        solo.onClick=[this]{
            if (stage.monitor.empty()) togglePart(currentId);
            else { stage.monitor={}; applyMonitor(); }
        };
        addAndMakeVisible(editParts); addAndMakeVisible(namePart); addAndMakeVisible(findPart);
        findPart.onClick=[this]{showSongParts();};
        findPart.setTooltip("Jump to a likely occurrence and follow its box");
        controls.onEditParts=[this]{editPartList();};
        editParts.onClick=controls.onEditParts;
        namePart.onClick=[this]{assignPartName();};
        namePart.setTooltip("Give the selected sound a name");
        addAndMakeVisible(percussionButton); addChildComponent(percussion);
        percussionButton.onClick=[this] {
            const bool show=!percussion.isVisible();
            percussion.setVisible(show);
            percussionButton.setButtonText(show?"Hide percussion":"Find percussion");
            if (!show) percussion.fullMix();
            resized(); repaint();
        };
        addAndMakeVisible(positionMenu);
        positionMenu.setName("Bar positions"); positionMenu.setScrollWheelEnabled(false);
        positionMenu.addItemList(trackingModes,1); positionMenu.setSelectedId(1,dontSendNotification);
        positionMenu.onChange=[this]{controls.selectPositions(positionMenu.getSelectedId());};
        addAndMakeVisible(viewMenu);
        viewMenu.setName("Stage view"); viewMenu.setScrollWheelEnabled(false);
        viewMenu.addItemList(stageViews,1); viewMenu.setSelectedId(int(stage.mapping.view),dontSendNotification);
        viewMenu.onChange=[this]{controls.selectView(viewMenu.getSelectedId());};
        addAndMakeVisible(stage); addAndMakeVisible(timeline); addAndMakeVisible(selector);
        addAndMakeVisible(viewport); viewport.setViewedComponent(&controls,false);
        viewport.setScrollOnDragMode(Viewport::ScrollOnDragMode::never);
        viewport.setScrollBarsShown(true,false); viewport.setScrollBarThickness(6);
        open.onClick=[this]{choose(false,false);}; reference.onClick=[this]{player.reference(); openCorrections({}); showFindings=false; percussion.fullMix(); clearSelection();};
        play.onClick=[this]{player.toggle();}; restart.onClick=[this]{seekOnTimeline(0);};
        addAndMakeVisible(partsTab); addAndMakeVisible(inspectTab); addAndMakeVisible(panel);
        for (auto* b:{&partsTab,&inspectTab,&tab}) {
            b->setColour(TextButton::buttonOnColourId,ink::mint);
            b->setColour(TextButton::textColourOnId,ink::background);
        }
        partsTab.onClick=[this]{
            if (!stage.mapping.stableParts) controls.selectPositions(1);
            if (energyOnly()) controls.selectView(int(StageView::perspective));
            switchSidebar(true,false);
            panel.reveal(currentId-1);
        };
        inspectTab.onClick=[this]{switchSidebar(false,false);};
        tab.onClick=[this]{switchSidebar(false,true);};
        panel.onAction=[this](auto a,int slot,int other){editAction(a,slot,other);};
        save.onClick=[this]{choose(true,true);}; recall.onClick=[this]{choose(true,false);};
        reset.onClick=[this]{applyPreset(defaults);};
        selector.onChange=[this]{
            const int id=selector.getSelectedId();
            if (id==autoSelect) clearSelection();
            else if (id>0 && id!=surveyBox) { clearSelection(); currentId=id; manualSelection=true; }
        };
        selector.setName("Inspect object");
        stage.onAssign=[this](int id){editAction(PartsPanel::Action::assign,id-1,-1);};
        stage.onSelect=[this](int id){
            if (id==surveyBox) return;
            if (stage.mapping.stableParts) { togglePart(id); panel.reveal(id-1); }
            else { clearSelection(); currentId=id; manualSelection=true; repaint(); }
        };
        timeline.setScrollWheelEnabled(false);
        timeline.setSliderStyle(Slider::LinearHorizontal); timeline.setTextBoxStyle(Slider::NoTextBox,false,0,0);
        timeline.setName("Playback position"); timeline.setRange(0,1,0);
        timeline.onDragStart=[this]{dragging=true;};
        timeline.onDragEnd=[this]{dragging=false; seekOnTimeline(player.duration()*timeline.getValue());};
        timeline.onValueChange=[this]{if (!dragging) {seekOnTimeline(player.duration()*timeline.getValue());}};
        play.setColour(TextButton::buttonColourId,ink::mint);
        play.setColour(TextButton::textColourOffId,ink::background);
        addAndMakeVisible(sensitivity);
        sensitivity.setName("Sensitivity");
        sensitivity.setTitle("Sensitivity");
        sensitivity.setTooltip("Raise sensitivity for more parts. At maximum, Stable parts shows every active match.");
        sensitivity.setScrollWheelEnabled(false);
        sensitivity.setSliderStyle(Slider::LinearHorizontal);
        sensitivity.setTextBoxStyle(Slider::NoTextBox,false,0,0);
        sensitivity.setRange(0,100,1);
        sensitivity.setTextValueSuffix("%");
        sensitivity.setPopupDisplayEnabled(true,true,this);
        sensitivity.setValue(sceneSettings.sensitivity,dontSendNotification);
        sensitivity.onValueChange=[this]{sceneSettings.sensitivity=float(sensitivity.getValue());};
        defaults=controls.preset();
        updateTab(); setSize(1120,710);
        if (initial.existsAsFile()) loadAudio(initial);
        else player.reference();
        startTimerHz(15);
    }
    ~MainView() override { stopTimer(); setLookAndFeel(nullptr); }
    bool keyPressed(const KeyPress& key) override {
        if (key.getModifiers().isCommandDown() && key.getKeyCode()=='Z' && stage.mapping.stableParts) {
            editAction(key.getModifiers().isShiftDown() ? PartsPanel::Action::redo : PartsPanel::Action::undo,-1,-1);
            return true;
        }
        if (key.getKeyCode()==KeyPress::spaceKey) {player.toggle(); return true;}
        if (key.getKeyCode()==KeyPress::homeKey) {seekOnTimeline(0); return true;}
        if (key.getModifiers().isCommandDown() && key.getTextCharacter()=='o') {choose(false,false); return true;}
        return false;
    }
    bool isInterestedInFileDrag(const StringArray& files) override {return files.size()==1;}
    void filesDropped(const StringArray& files,int,int) override {if (!files.isEmpty()) loadAudio(File(files[0]));}
    void resized() override {
        auto r=getLocalBounds().reduced(22,0); auto head=r.removeFromTop(72);
        open.setBounds(head.removeFromRight(92).withSizeKeepingCentre(92,34));
        head.removeFromRight(8); reference.setBounds(head.removeFromRight(115).withSizeKeepingCentre(115,34));
        head.removeFromRight(8); percussionButton.setBounds(head.removeFromRight(128).withSizeKeepingCentre(128,34));
        head.removeFromRight(8); editParts.setBounds(head.removeFromRight(94).withSizeKeepingCentre(94,34));
        head.removeFromRight(8); findPart.setBounds(head.removeFromRight(106).withSizeKeepingCentre(106,34));
        r.removeFromBottom(37); transport=r.removeFromBottom(84); r.removeFromBottom(12);
        sidebar=r.removeFromRight(std::clamp(int(.28f*getWidth()),252,320)); r.removeFromRight(12);
        view=r;
        auto header=view.withHeight(39);
        header.removeFromRight(124);
        sensitivity.setBounds(header.removeFromRight(std::min(155,view.getWidth()/4)).reduced(2,4));
        auto menus=header.withTrimmedRight(78);
        positionMenu.setVisible(menus.getWidth()>=289);
        viewMenu.setBounds(menus.removeFromLeft(std::min(178,menus.getWidth()-(positionMenu.isVisible()?122:0))).reduced(0,4));
        if (positionMenu.isVisible()) positionMenu.setBounds(menus.withTrimmedLeft(5).removeFromLeft(128).reduced(0,4));
        auto plot=view.withTrimmedTop(41);
        if (percussion.isVisible()) {
            percussion.setBounds(plot.removeFromBottom(std::clamp(int(plot.getHeight()*.42f),150,210)));
            plot.removeFromBottom(6);
        }
        stage.setBounds(plot); auto side=sidebar.reduced(14);
        auto row=sidebar.reduced(10,14).removeFromTop(29);
        const auto tabWidth=(row.getWidth()-8)/3;
        partsTab.setBounds(row.removeFromLeft(tabWidth)); row.removeFromLeft(4);
        inspectTab.setBounds(row.removeFromLeft(tabWidth)); row.removeFromLeft(4);
        tab.setBounds(row);
        panel.setBounds(side.expanded(5,3).withTrimmedTop(39));
        side.removeFromTop(42);
        auto selectionRow=side.removeFromTop(29);
        namePart.setBounds(selectionRow.removeFromRight(70)); selectionRow.removeFromRight(4);
        selector.setBounds(selectionRow);
        auto full=sidebar.reduced(12).withTrimmedTop(45);
        auto foot=full.removeFromBottom(29);
        int buttonWidth=(foot.getWidth()-10)/3;
        save.setBounds(foot.removeFromLeft(buttonWidth)); foot.removeFromLeft(5);
        recall.setBounds(foot.removeFromLeft(buttonWidth)); foot.removeFromLeft(5); reset.setBounds(foot);
        viewport.setBounds(full.withTrimmedBottom(5)); controls.setSize(full.getWidth()-8,controls.getHeight());
        auto bar=transport.reduced(14,0); bar.removeFromTop(33); bar.removeFromBottom(10);
        play.setBounds(bar.removeFromLeft(64)); bar.removeFromLeft(6); restart.setBounds(bar.removeFromLeft(69));
        if (solo.isVisible()) {
            bar.removeFromLeft(6);
            solo.setBounds(bar.removeFromLeft(88));
        }
        bar.removeFromLeft(10); bar.removeFromRight(122); timeline.setBounds(bar);
    }
    void paint(Graphics& g) override {
        g.fillAll(ink::background);
        auto r=getLocalBounds().toFloat();
        auto badge=Rectangle<float>(23,21,32,30);
        g.setColour(ink::mint);
        for (int i=0;i<4;++i) {
            float x=badge.getX()+i*7, hh=std::array<float,4>{12,23,17,9}[i];
            g.fillRoundedRectangle(x,badge.getCentreY()-hh/2,4,hh,2);
        }
        ink::text(g,"Soundstage",{66,13,185,45},29,ink::paper,Justification::centredLeft,true);
        g.setColour(ink::line); g.drawHorizontalLine(69,22,float(getWidth()-22));
        auto dial=sensitivity.getBounds().toFloat();
        ink::text(g,"Sensitivity",{dial.getX()-77,dial.getY(),75,dial.getHeight()},13,ink::muted);
        const String shown(int(stage.frame.objects.size()));
        String count=shown+" / "+String(sceneSettings.objectLimit())+" bars";
        if (stage.mapping.stableParts) {
            const int guides=int(std::count_if(stage.frame.objects.begin(),stage.frame.objects.end(),[](auto& o){return o.guide;}));
            const String active(int(stage.frame.objects.size())-guides);
            count=stage.parts.song() ? active+" of "+String(stage.songParts.count())+" on stage" : String{};
            if (guides) count=active+" + "+String(guides)+(guides==1 ? " outline" : " outlines");
        }
        ink::text(g,energyOnly() ? "Energy only" : count,view.toFloat().withHeight(39),13,ink::muted,
                  Justification::centredRight);
        drawPanel(g,sidebar); drawPanel(g,transport);
        auto inside=sidebar.toFloat().reduced(14);
        if (!settings && !partsOpen) drawInspector(g,inside.withTrimmedTop(83));
        auto top=transport.toFloat().reduced(15,0).removeFromTop(35);
        auto monitor=top.removeFromRight(player.monitoringParts() ? 285.f : 140.f);
        ink::text(g,player.title().isEmpty()?"Open a stereo file":player.title(),top,16,ink::paper,
                  Justification::centredLeft,true);
        if (player.monitoringParts())
            ink::text(g,monitorText,monitor,14,player.soloing() ? Colour(0xffedbd79) : Colour(0xfff29689),Justification::centredRight,true);
        else
            ink::text(g,player.isReference()?"Synthetic stereo fixture":String(player.sampleRate()/1000,1)+" kHz stereo",
                      monitor,12,ink::muted,Justification::centredRight);
        ink::text(g,timecode(dragging ? timeline.getValue()*player.duration() : player.position())+"  /  "+timecode(player.duration()),
                  transport.toFloat().reduced(14,0).withTrimmedTop(27),13,ink::paper,Justification::centredRight);
        auto diagnostics=r.reduced(22,0).removeFromBottom(36);
        String info=String(config.fftSize)+" FFT     "+String(config.lookaheadMs)+" ms lookahead     "
            +String(player.analysisMs(),1)+" ms analysis     "+String(lagMs)+" ms frame age     "+(player.hasDeviceTimestamp()?"Device clock":"Driver latency");
        ink::text(g,info,diagnostics.withTrimmedRight(205),12,ink::muted);
        auto output=player.deviceError().isNotEmpty()?player.deviceError():
            String(player.blockSize())+" samples / "+String(player.outputLatencyMs())+" ms out     "+String(player.underruns())+" underruns";
        ink::text(g,output,diagnostics,12,ink::muted,Justification::centredRight);
    }
private:
    static void drawPanel(Graphics& g,Rectangle<int> r) {
        g.setColour(ink::panel); g.fillRoundedRectangle(r.toFloat(),8);
        g.setColour(ink::line); g.drawRoundedRectangle(r.toFloat().reduced(.5f),8,1);
    }
    const stage::Object* selected() const {
        for (auto& o : stage.frame.objects) if (o.id==currentId) return &o;
        return nullptr;
    }
    bool energyOnly() const { return stage.mapping.view==StageView::frequency && stage.mapping.energyLayer==2; }
    void drawInspector(Graphics& g,Rectangle<float> area) {
        if (energyOnly()) {
            ink::text(g,"Stereo energy before object grouping",area.removeFromTop(30),14,ink::muted);
            return;
        }
        auto* o=selected();
        if (o && o->guide) {
            ink::text(g,stage.songParts.label(o->id-1),area.removeFromTop(30),16,ink::paper);
            ink::text(g,"Position only. No current match.",area.removeFromTop(24),14,ink::muted);
            ink::text(g,"Use the time in Parts to hear an example.",area.removeFromTop(24),13,ink::muted);
            return;
        }
        if (!o) {
            String message=player.preparingScene() ? "Locating passage..." : focusPart>=0 ? (stage.mapping.stableParts ? stage.songParts.name(focusPart) : stage.parts.name(focusPart))+" is inactive here"
                          : manualSelection ? "Selected part is out of view" : "No object at this position";
            ink::text(g,message,area.removeFromTop(30),14,ink::muted);
            return;
        }
        auto headline=area.removeFromTop(40);
        g.setColour(ink::colour(o->id)); g.fillRoundedRectangle(headline.getX(),headline.getCentreY()-4,22,8,3);
        ink::text(g,ink::frequency(o->centreHz),headline.withTrimmedLeft(33),23,ink::paper,Justification::centredLeft,true);
        auto row=[&](String label,String val) {
            auto rr=area.removeFromTop(std::min(23.f,(sidebar.getHeight()-205.f)/13.f));
            ink::text(g,label,rr,13,ink::muted);
            ink::text(g,val,rr,13,ink::paper,Justification::centredRight);
        };
        auto section=[&](String name) {
            area.removeFromTop(7); g.setColour(ink::line); g.drawLine(area.getX(),area.getY(),area.getRight(),area.getY());
            area.removeFromTop(4); ink::text(g,name,area.removeFromTop(21),12,ink::mint,Justification::centredLeft,true);
        };
        auto pan=[](float x){return String(int(std::round(std::abs(x)*100)))+(std::abs(x)<.005?" C":x<0?" L":" R");};
        if (stage.mapping.labelMode==1) {
            const auto guess=stage.labelFor(*o);
            auto rr=area.removeFromTop(std::min(23.f,(sidebar.getHeight()-205.f)/13.f));
            const bool unnamed=!guess.confirmed && (stage.mapping.stableParts ? stage.songParts.source(guess.index) : guess.index)>=stage.parts.nameCount();
            ink::text(g,unnamed ? "Sound" : guess.confirmed ? "Part name" : "Instrument guess",rr.removeFromLeft(100),13,ink::muted);
            String name="Uncertain";
            if (guess.index>=0) name=stage.displayName(guess);
            ink::text(g,name,rr,13,ink::paper,Justification::centredRight);
        }
        row("Stereo balance",pan(o->pan));
        row("Stereo bounds",pan(o->left)+"  /  "+pan(o->right));
        row("Smoothed "+String(roundToInt(config.coverage*100))+"% band",ink::frequency(o->lowHz)+" - "+ink::frequency(o->highHz));
        row("RMS level",o->rmsDbfs<=-120 ? (stage.mapping.stableParts ? String("No match now") : String::fromUTF8("−∞")) : String(o->rmsDbfs,1)+" dBFS");
        row("Relative to loudest",o->belowLoudestDb<=-120 ? String::fromUTF8("—") : String(o->belowLoudestDb,1)+" dB");
        row("Tracking",o->releasing ? (o->presence<1 ? "Fading" : "Between hits")
                                    : o->trebleSide ? "Treble region" : "Active");
        section("DEPTH ESTIMATE");
        row("Near 0  /  far 1",String(stage.mappedDepth(*o),2));
        row("Reflection share",String(roundToInt(100*o->reflectedPower/std::max(1e-12f,o->directPower+o->reflectedPower)))+"%");
        row("Delay evidence",String(o->delayedEvidence,2));
        row("LF / HF loss",String(o->lowLoss,2)+"  /  "+String(o->highLoss,2));
        section("STEREO EVIDENCE");
        row("Coherence",String(o->coherence,2));
        row("Side energy",String(roundToInt(100*o->sideFraction))+"%");
        row("Track confidence",String(roundToInt(100*o->confidence))+"%");
    }
    void switchSidebar(bool parts,bool showSettings) {
        partsOpen=parts; settings=showSettings;
        updateTab(); resized(); repaint();
    }
    void updateTab() {
        const bool inspect=!partsOpen && !settings;
        partsTab.setToggleState(partsOpen,dontSendNotification);
        inspectTab.setToggleState(inspect,dontSendNotification);
        tab.setToggleState(settings,dontSendNotification);
        panel.setVisible(partsOpen);
        viewport.setVisible(settings); selector.setVisible(inspect); namePart.setVisible(inspect);
        for (auto* b : {&save,&recall,&reset}) b->setVisible(settings);
    }
    void showSongParts() {
        if (player.scanProgress()<0) {player.scanSong(); return;}
        auto song=stage.parts.song();
        if (!song) return;
        PopupMenu menu;
        const auto& parts=stage.parts;
        if (stage.mapping.stableParts) {
            const auto& map=stage.songParts;
            if (manualSelection || focusPart>=0) menu.addItem(map.size()+1,"Stop following");
            menu.addSectionHeader(String(map.count())+" parts in this song");
            for (int i=0;i<map.size();++i) if (map.visible(i)) {
                menu.addItem(i+1,map.label(i)+"    "+timecode(map.exampleTime(i,player.sampleRate())),true,currentId==i+1);
            }
            bool header=false;
            for (int i=0;i<parts.nameCount();++i) if (!parts.passage(i)) {
                if (!header) menu.addSectionHeader("Unmatched search names");
                header=true;
                menu.addItem(map.size()+2+i,parts.name(i)+"    "+parts.findings()[size_t(i)].status,false);
            }
            menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&findPart),
                [safe=Component::SafePointer<MainView>(this),rev=revision](int id) {
                    if (!safe || id<=0 || rev!=safe->revision) return;
                    if (id>safe->stage.songParts.size()) { safe->clearSelection(); return; }
                    safe->editAction(PartsPanel::Action::jump,id-1,-1);
                });
            return;
        }
        if (focusPart>=0) menu.addItem(parts.size()+1,"Stop following");
        const int extra=parts.size()-parts.nameCount();
        const int named=parts.foundCount()-extra;
        auto addResult=[&](int i) {
            const auto* region=parts.passage(i);
            if (!region) return;
            const auto pan=region->passage.pan;
            const String side=std::abs(pan)<.05f ? String("centre") : String(roundToInt(std::abs(pan)*100))+"% "+(pan<0 ? "left" : "right");
            String item=parts.name(i)+"    "+timecode(region->sample/player.sampleRate())
                +"    "+ink::frequency(region->passage.centreHz)+"    "+side;
            if (stage.mapping.stableParts && !energyOnly()) {
                for (const auto& o:stage.frame.objects)
                    if (o.id==i+1) item+=o.releasing ? "    held" : "    playing";
            }
            menu.addItem(i+1,item,true,i==focusPart);
        };
        if (parts.nameCount()>0) {
            menu.addSectionHeader(String(named)+" of "+String(parts.nameCount())+" names matched");
            for (int i=0;i<parts.nameCount();++i) addResult(i);
        }
        if (extra>0) {
            menu.addSectionHeader(String(extra)+" other recurring sounds");
            for (int i=parts.nameCount();i<parts.size();++i) addResult(i);
        }
        if (named<parts.nameCount()) {
            menu.addSectionHeader("Unmatched names");
            for (int i=0;i<parts.nameCount();++i)
                if (!parts.passage(i)) menu.addItem(i+1,parts.name(i)+"    "+parts.findings()[size_t(i)].status,false);
        }
        if (parts.size()==0) menu.addSectionHeader("No recurring sounds found");
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&findPart),
            [safe=Component::SafePointer<MainView>(this),song](int id) {
                if (!safe || !id || safe->stage.parts.song()!=song) return;
                safe->clearSelection();
                const auto* region=safe->stage.parts.passage(id-1);
                if (!region) return;
                safe->focusPart=id-1;
                safe->stage.following=safe->stage.parts.label(id-1);
                // A search asks for a box even when the plane is set to energy only.
                if (safe->energyOnly()) safe->controls.selectView(int(StageView::perspective));
                // Seek just inside the measured hop. With compressed audio,
                // restarting the decoder can shift its energy centroid slightly.
                const auto rate=safe->player.sampleRate();
                const auto halfHop=std::min(.0075,safe->config.fftSize/(4*rate));
                safe->player.seek(region->sample/rate+halfHop-safe->trimMs*.001);
            });
    }
    void followSongPart() {
        const auto* region=stage.parts.passage(focusPart);
        if (!region) return;
        auto strongest=[&](const std::vector<stage::Object>& objects) {
            const stage::Object* best=nullptr;
            float score=0;
            for (const auto& o:objects) {
                if (o.releasing) continue;
                const auto m=stage.parts.match(o,stage.frame.sample);
                const float fit=m.score+(currentId==o.id ? .045f : 0.f);
                if (m.index==focusPart && fit>score) {score=fit; best=&o;}
            }
            return best;
        };
        auto& frame=stage.frame;
        if (auto* shown=strongest(frame.objects)) { currentId=shown->id; return; }
        // Include a quiet measured group that missed the sensitivity gate while
        // following its name. The next ordinary frame restores the normal set.
        const stage::Object* quiet=nullptr;
        if (const auto* raw=player.measuredFrame(frame.sample)) quiet=strongest(raw->objects);
        if (!quiet && std::abs(frame.sample-region->sample)<=player.sampleRate()*.016)
            quiet=&region->passage;
        currentId=0;
        if (!quiet) return;
        auto box=*quiet; box.id=surveyBox;
        if (int(frame.objects.size())>=sceneSettings.objectLimit()) {
            auto weakest=std::min_element(frame.objects.begin(),frame.objects.end(),[](const auto& a,const auto& b){
                if (a.releasing!=b.releasing) return a.releasing;
                return a.rmsDbfs<b.rmsDbfs;
            });
            *weakest=box;
        } else frame.objects.push_back(box);
        currentId=surveyBox;
    }
    void timerCallback() override {
        const bool preparing=player.preparingScene();
        const auto previousSample=stage.frame.sample;
        const auto previousCount=stage.frame.objects.size();
        const int previousSelection=stage.selection;
        player.pollDevice(); stage.sensitivity=sceneSettings.sensitivity; stage.frame=player.scene(sceneSettings,trimMs);
        const bool canSolo=stage.mapping.stableParts && !energyOnly();
        if (!canSolo && player.monitoringParts()) percussion.fullMix();
        if (!player.monitoringParts() && !stage.monitor.empty()) {
            stage.monitor={};
            repaint();
        }
        if (lastMapping.stableParts!=stage.mapping.stableParts) {
            clearSelection(); stable.reset();
            if (!settings) switchSidebar(stage.mapping.stableParts,false);
        }
        if (trackGeneration!=player.trackGeneration()) {
            stable.reset();
            trackGeneration=player.trackGeneration();
            stage.parts.clearTrackIds(); stage.namesChanged(); listed.clear();
        }
        auto index=player.songIndex();
        if (index!=stage.parts.song()) {
            clearSelection(); stable.reset(); stage.parts.useSong(index); refreshParts();
        }
        const int percent=player.scanProgress();
        findPart.setEnabled(percent<0 || bool(index));
        findPart.setButtonText(percent<0 ? "Retry scan" : !index ? "Scan "+String(percent)+"%"
            : focusPart>=0 ? stage.following : "Find a part...");
        if (showFindings && index && Component::getNumCurrentlyModalComponents()==0) {
            showFindings=false; showSongParts();
        }
        if (percussion.isVisible()) percussion.update(stage.frame.sample);
        stage.stableStatus.clear();
        stage.songTime=player.sampleRate()>0 ? stage.frame.sample/player.sampleRate() : 0.;
        if (stage.mapping.stableParts) {
            const int preferred=focusPart>=0 ? focusPart : manualSelection ? currentId-1 : -1;
            const int found=stage.songParts.count();
            stage.frame.objects=stable.boxes(stage.songParts,player.measurements(),stage.frame.sample,
                player.sampleRate(),sceneSettings.holdSeconds,sceneSettings.partLimit(found),preferred,sceneSettings.motionSeconds,
                config.coverage,panel.showingAll(),stage.monitor);
            if (!index) stage.stableStatus=percent<0 ? "Part scan unavailable" : "Scanning for recurring parts...";
            else if (!found) stage.stableStatus=stage.parts.foundCount() ? "All parts hidden" : "No clear matches. Edit the search list or choose Live tracking.";
            else if (player.preparingScene()) stage.stableStatus="Locating passage...";
            else if (stage.frame.objects.empty()) stage.stableStatus="No parts active here";
            if (focusPart>=0) currentId=focusPart+1;
        } else if (focusPart>=0) followSongPart();
        if (focusPart<0 && !manualSelection && !selected()) {
            auto best=std::max_element(stage.frame.objects.begin(),stage.frame.objects.end(),
                [](const auto& a,const auto& b){return a.relativeDb<b.relativeDb;});
            currentId=best==stage.frame.objects.end() ? 0 : best->id;
        }
        bool wasPinned=stage.pinned.has_value();
        if (focusPart>=0 || (manualSelection && stage.mapping.stableParts)) {
            if (const auto* part=selected()) stage.pinned=*part; else stage.pinned.reset();
        } else if (manualSelection) {
            if (const auto* part=selected()) stage.pinned=*part;
        } else stage.pinned.reset();
        stage.selection=currentId; selector.setEnabled(!energyOnly());
        namePart.setEnabled(!energyOnly() && (stage.mapping.stableParts ? stage.songParts.visible(currentId-1)
                                                                        : selected()!=nullptr || stage.pinned.has_value()));
        if (!selector.isPopupActive()) {
            std::vector<int> ids;
            for (auto& o : stage.frame.objects) ids.push_back(o.id);
            const bool inactive=(manualSelection || (focusPart>=0 && stage.mapping.stableParts)) && !selected();
            if (inactive) ids.push_back(currentId);
            if (ids!=listed || selector.getNumItems()==0 || selectionMissing!=inactive) {
                selectionMissing=inactive;
                listed=ids; selector.clear(dontSendNotification);
                selector.addItem("Auto-select",autoSelect);
                for (int id : ids) {
                    if (stage.mapping.stableParts && id>0 && id<=stage.songParts.size()) {
                        selector.addItem(stage.songParts.label(id-1)+(selectionMissing && id==currentId ? " (inactive)" : ""),id);
                        continue;
                    }
                    auto label=stage.parts.assignedName(id);
                    if (label.isNotEmpty()) label+=" / ";
                    selector.addItem(id==surveyBox ? stage.following+" (song scan)" : label+"Part "+String(id)+(selectionMissing && id==currentId?" (out of view)":""),id);
                }
            }
            selector.setSelectedId(currentId,dontSendNotification);
        }
        stage.coverage=config.coverage;
        positionMenu.setSelectedId(stage.mapping.stableParts?1:2,dontSendNotification);
        viewMenu.setSelectedId(int(stage.mapping.view),dontSendNotification);
        if (solo.isVisible()!=canSolo) { solo.setVisible(canSolo); resized(); }
        if (solo.getToggleState()!=player.monitoringParts()) {
            solo.setToggleState(player.monitoringParts(),dontSendNotification);
            solo.setButtonText(player.monitoringParts() ? "Full mix" : "Solo part");
            repaint();
        }
        solo.setEnabled(player.monitoringParts() || (canSolo && stage.songParts.visible(currentId-1)));
        if (partsOpen) panel.update(stable.meters(),currentId-1,percent,stage.monitor,stage.songTime);
        play.setButtonText(player.playing()?"Pause":"Play");
        play.setEnabled(player.duration()>0 && player.deviceError().isEmpty());
        if (!dragging && player.duration()>0) timeline.setValue(player.position()/player.duration(),dontSendNotification);
        lagMs=roundToInt(player.frameAgeMs());
        const auto playing=player.playing();
        const auto timeTick=int(player.position()*10);
        const bool geometryChanged=preparing!=player.preparingScene() || previousSample!=stage.frame.sample || previousCount!=stage.frame.objects.size()
            || wasPinned!=stage.pinned.has_value() || previousSelection!=stage.selection || lastMapping!=stage.mapping || lastSceneSettings!=sceneSettings;
        const bool statusChanged=playing!=lastPlaying || timeTick!=lastTimeTick || player.title()!=lastTitle
            || player.deviceError()!=lastDeviceError || config.lookaheadMs!=lastLookahead || config.fftSize!=lastFft;
        if (statusChanged || (geometryChanged && !playing)) repaint();
        else if (geometryChanged) stage.repaint();
        if (playing!=lastPlaying) startTimerHz(playing ? 60 : 15);
        lastPlaying=playing; lastTimeTick=timeTick; lastMapping=stage.mapping; lastSceneSettings=sceneSettings;
        lastTitle=player.title(); lastDeviceError=player.deviceError();
        lastLookahead=config.lookaheadMs; lastFft=config.fftSize;
    }
    void refreshParts(bool retainMonitor=false) {
        if (!retainMonitor) {
            stage.monitor={};
            if (player.monitoringParts()) percussion.fullMix();
        }
        ++revision;
        stable.reset(); listed.clear();
        stage.songParts.sync();
        stage.frame.objects.clear(); stage.pinned.reset();
        panel.rebuild(player.sampleRate());
        stage.namesChanged(); repaint();
    }
    void openCorrections(const File& file) {
        stage.parts.useSong({});
        stage.songParts.reset();
        sourceFile=file;
        recordingKey=partfiles::recordingKey(file);
        correctionFile=File{};
        if (file.existsAsFile()) {
            // Keep the recording untouched. A replacement at the same path
            // gets a fresh layout, even when the title stays the same.
            const auto key=file.getFullPathName()+"|"+String(file.getSize())+"|"+String(file.getLastModificationTime().toMilliseconds());
            auto folder=File::getSpecialLocation(File::userApplicationDataDirectory);
           #if JUCE_MAC
            folder=folder.getChildFile("Application Support");
           #endif
            correctionFile=folder.getChildFile("Soundstage").getChildFile("Parts")
                .getChildFile(String::toHexString(key.hashCode64())+".json");
            if (correctionFile.existsAsFile()) {
                auto data=JSON::parse(correctionFile);
                if (!stage.songParts.restore(data["groups"]) || !stage.parts.restore(data["search"],{}))
                    showError("Could not read the saved parts for this song.");
            }
        }
        controls.updatePartCount();
        refreshParts();
    }
    void saveCorrections() {
        if (correctionFile==File{}) return;
        if (correctionFile.getParentDirectory().createDirectory().failed() ||
            !correctionFile.replaceWithText(partfiles::encode(stage.songParts,recordingKey)))
            showError("The edits are active, but could not be saved for the next session.");
    }
    void importEdits(const File& file) {
        const auto data=JSON::parse(file);
        if (data["format"].toString()!="Soundstage parts 1") {
            showError("Choose a Soundstage part edits JSON file."); return;
        }
        if (recordingKey.isEmpty() || data["recording"].toString()!=recordingKey) {
            showError("This layout belongs to a different recording. Open the original audio or an exact copy first.");
            return;
        }
        PartNames names;
        SongParts test(names);
        if (!names.restore(data["search"],{}) || !test.restore(data["groups"])) {
            showError("The saved part edits are damaged."); return;
        }
        const auto options=MessageBoxOptions().withTitle("Load part edits?")
            .withMessage("Replace the current names, groups and undo history with "+file.getFileName()+"?")
            .withButton("Load edits").withButton("Cancel");
        AlertWindow::showAsync(options,[safe=Component::SafePointer<MainView>(this),rev=revision,data](int choice){
            if (choice!=1 || !safe || safe->revision!=rev) return;
            safe->stage.parts.restore(data["search"],{});
            safe->stage.songParts.restore(data["groups"]);
            safe->controls.updatePartCount();
            safe->stage.monitor={};
            safe->afterEdit(-1);
        });
    }
    void choosePartsFile(PartsPanel::Action action,int slot) {
        using Action=PartsPanel::Action;
        if (!stage.parts.song() || (action==Action::exportOne && !stage.songParts.visible(slot))) return;
        const bool folder=action==Action::exportAll;
        const bool load=action==Action::loadEdits;
        const bool layout=load || action==Action::saveEdits;
        const String ext=layout ? ".json" : ".wav";
        const auto song=PartExport::safeName(player.isReference() ? player.title() : sourceFile.getFileNameWithoutExtension());
        auto start=sourceFile==File{} ? File::getSpecialLocation(File::userMusicDirectory) : sourceFile.getParentDirectory();
        const String suffix=layout ? " - Parts" : action==Action::exportMix ? " - Muted mix" :
            folder ? " - Parts" : " - "+PartExport::safeName(stage.songParts.name(slot));
        if (!folder && !load) start=start.getNonexistentChildFile(song+suffix,ext);
        chooser=std::make_unique<FileChooser>(folder ? "Choose a location for a new parts folder" :
            load ? "Load part edits" : layout ? "Save part edits" : "Export stereo WAV",
            start,folder ? String{} : "*"+ext);
        const int mode=folder ? FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories :
            (load ? FileBrowserComponent::openMode : FileBrowserComponent::saveMode|FileBrowserComponent::warnAboutOverwriting)
                |FileBrowserComponent::canSelectFiles;
        chooser->launchAsync(mode,[safe=Component::SafePointer<MainView>(this),rev=revision,action,slot,folder,load,ext,song](const FileChooser& fc){
            if (!safe || safe->revision!=rev) return;
            auto f=fc.getResult();
            if (f==File{}) return;
            if (load) {safe->importEdits(f); return;}
            if (folder) f=f.getNonexistentChildFile(song+" - Parts",{});
            else if (!f.hasFileExtension(ext)) f=f.getParentDirectory().getNonexistentChildFile(f.getFileName(),ext);
            safe->exportParts(action,slot,f);
        });
    }
    void exportParts(PartsPanel::Action action,int slot,const File& destination) {
        using Action=PartsPanel::Action;
        if (destination==sourceFile || (destination.exists() && sourceFile.existsAsFile() &&
            sourceFile.getFileIdentifier()!=0 && destination.getFileIdentifier()==sourceFile.getFileIdentifier())) {
            showError("Choose a different filename to keep the source recording safe."); return;
        }
        if (recordingKey.isEmpty() || partfiles::recordingKey(sourceFile)!=recordingKey) {
            showError("The recording has changed or is no longer available. Reopen it before exporting."); return;
        }
        const auto& map=stage.songParts;
        if (action==Action::saveEdits) {
            if (!destination.replaceWithText(partfiles::encode(map,recordingKey))) showError("Could not save part edits.");
            return;
        }
        auto input=player.exportReader();
        if (!input) {showError("Could not open the recording for export."); return;}
        PartExport job;
        job.destination=destination;
        if (action==Action::exportMix) {
            job.tracks.push_back({"Muted mix",map.target(stage.monitor.mutes),stage::SpectralSolo::Output::remainder});
        } else if (action==Action::exportOne) {
            job.tracks.push_back({map.name(slot),map.target(slot)});
        } else {
            job.edits=partfiles::encode(map,recordingKey);
            std::vector<int> slots;
            for (int i=0;i<map.size();++i) if (map.visible(i)) slots.push_back(i);
            std::stable_sort(slots.begin(),slots.end(),[&](int a,int b){return map.source(a)<map.source(b);});
            for (int i:slots) job.tracks.push_back({map.name(i),map.target(i)});
        }
        exporter=std::make_unique<partfiles::ExportWindow>(*this,std::move(input),std::move(job));
        exporter->launchThread();
    }
    void afterEdit(int slot) {
        clearSelection();
        refreshParts(true);
        stage.monitor.prune(stage.songParts);
        if (!stage.monitor.empty() || player.monitoringParts()) applyMonitor();
        if (stage.songParts.visible(slot)) {
            currentId=slot+1; manualSelection=true;
            panel.reveal(slot);
        }
        saveCorrections();
    }
    void renameSlot(int i) {
        if (!stage.songParts.visible(i)) return;
        PartNameEditor::open(*this,stage.parts,i+1,stage.songParts.name(i),
            [safe=Component::SafePointer<MainView>(this),i,rev=revision](String name) {
                if (!safe || rev!=safe->revision) return;
                auto& map=safe->stage.songParts;
                const int other=map.duplicate(i,name);
                if (other<0) {
                    if (map.rename(i,name)) safe->afterEdit(i);
                    return;
                }
                auto options=MessageBoxOptions().withTitle("Merge these parts?")
                    .withMessage("Another part is called "+name+". Merge their boxes and solo masks, or keep two separate parts with that name.")
                    .withButton("Merge").withButton("Keep separate").withButton("Cancel");
                AlertWindow::showAsync(options,[safe,rev,i,other,name](int choice) {
                    if (!safe || rev!=safe->revision) return;
                    auto& layout=safe->stage.songParts;
                    if (choice==1) safe->mergeParts(i,other,name);
                    if (choice==2 && layout.rename(i,name)) safe->afterEdit(i);
                });
            },true);
    }
    void mergeParts(int i,int other,String name={}) {
        if (!stage.songParts.merge(i,other,name)) return;
        stage.monitor.merged(i,other);
        afterEdit(other);
    }
    void editAction(PartsPanel::Action action,int i,int other) {
        using Action=PartsPanel::Action;
        auto& map=stage.songParts;
        if (!stage.mapping.stableParts) return;
        if (action==Action::undo || action==Action::redo) {
            if (action==Action::undo ? map.undo() : map.redo()) {
                stage.monitor={};
                afterEdit(-1);
            }
            return;
        }
        if (action==Action::exportOne || action==Action::exportAll || action==Action::exportMix ||
            action==Action::saveEdits || action==Action::loadEdits) {
            choosePartsFile(action,i);
            return;
        }
        if (action==Action::recover || action==Action::addRegion) {
            const int restored=action==Action::recover ? map.recover(other) : map.addRegion(other);
            if (restored>=0) afterEdit(restored);
            return;
        }
        if (action==Action::restore) {
            if (map.hide(other,false)) afterEdit(other);
            return;
        }
        if (!map.visible(i)) return;
        if (energyOnly()) controls.selectView(int(StageView::perspective));
        switch (action) {
            case Action::solo: togglePart(i+1); break;
            case Action::mute: togglePart(i+1,true); break;
            case Action::select:
            case Action::jumpSpan:
            case Action::jump: {
                focusPart=-1; stage.following.clear();
                manualSelection=true; currentId=i+1;
                if (action==Action::jumpSpan) {
                    player.seek(map.pieces(i).at(size_t(other)).span.start);
                    panel.reveal(i);
                } else if (action==Action::jump) {
                    const auto rate=player.sampleRate();
                    const auto halfHop=std::min(.0075,config.fftSize/(4*rate));
                    player.seek(map.exampleTime(i,rate)+halfHop-trimMs*.001);
                    panel.reveal(i);
                }
                repaint();
                break;
            }
            case Action::rename: renameSlot(i); break;
            case Action::hide:
                if (map.hide(i,true)) afterEdit(currentId-1);
                break;
            case Action::merge:
                mergeParts(i,other);
                break;
            case Action::assign:
                PartsPanel::assignDialog(*this,player,map,i,
                    [safe=Component::SafePointer<MainView>(this),rev=revision,i](int to,SongParts::Span range,String name) {
                        if (!safe || rev!=safe->revision) return;
                        const int dest=safe->stage.songParts.assign(i,to,range,safe->player.duration(),name);
                        if (dest<0) return;
                        auto& monitor=safe->stage.monitor;
                        if (monitor.solos.erase(i)) {
                            monitor.solos.insert(dest);
                            monitor.mutes.erase(dest);
                        }
                        safe->afterEdit(dest);
                    });
                break;
            case Action::split:
                PartsPanel::splitDialog(*this,player,map,i,
                    [safe=Component::SafePointer<MainView>(this),rev=revision,i](SongParts::Axis axis,float cut,SongParts::Timing pattern) {
                        if (!safe || rev!=safe->revision) return;
                        auto& parts=safe->stage.songParts;
                        int second=pattern ? parts.splitByTiming(i,pattern) : parts.split(i,axis,cut);
                        if (second>=0) {
                            safe->stage.monitor.split(i,second);
                            safe->afterEdit(second);
                        }
                    });
                break;
            default: break;
        }
    }
    void namesChanged() {
        stable.reset();
        if (focusPart>=0 || stage.mapping.stableParts) clearSelection();
        listed.clear();
        controls.updatePartCount();
        refreshParts();
        if (stage.mapping.stableParts || stage.songParts.canUndo()) saveCorrections();
    }
    void editPartList() {
        PartNameEditor::open(*this,stage.parts,0,{},[safe=Component::SafePointer<MainView>(this)](String text) {
            if (safe) { safe->stage.parts.edit(text); safe->namesChanged(); safe->showFindings=true; }
        });
    }
    void assignPartName() {
        if (stage.mapping.stableParts) {renameSlot(currentId-1); return;}
        const auto* part=selected();
        if (!part && stage.pinned && stage.pinned->id==currentId) part=&*stage.pinned;
        if (!part) return;
        currentId=part->id; manualSelection=true; stage.pinned=*part;
        const auto match=stage.labelFor(*part);
        const auto current=match.index>=0 && match.index<stage.parts.nameCount() ? stage.parts.name(match.index) : String{};
        PartNameEditor::open(*this,stage.parts,part->id,current,
            [safe=Component::SafePointer<MainView>(this),snapshot=*part,live=!stage.mapping.stableParts,generation=trackGeneration](String name) {
                if (!safe) return;
                safe->stage.parts.assign(name,snapshot,live && snapshot.id!=surveyBox && generation==safe->player.trackGeneration());
                safe->namesChanged();
            });
    }
    void applyPreset(const var& value) {
        loadingPreset=true; bool ok=controls.restore(value); loadingPreset=false;
        if (ok) { if (player.configure(config)) clearSelection(); namesChanged(); } else showError("Could not read the settings in this preset.");
    }
    void showError(String message) {
        AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon,"Soundstage",message);
    }
    void seekOnTimeline(double seconds) {
        if (!stage.mapping.stableParts) clearSelection();
        player.seek(seconds);
    }
    void applyMonitor() {
        const auto& m=stage.monitor;
        if (m.empty()) percussion.fullMix();
        else {
            if (!player.monitoringParts()) percussion.fullMix();
            const bool mute=m.solos.empty();
            const auto& slots=mute ? m.mutes : m.solos;
            auto target=stage.songParts.target(slots);
            monitorText=mute ? "MUTED   " : "SOLO   ";
            monitorText+=slots.size()==1 ? stage.songParts.name(*slots.begin()) : String(slots.size())+" parts";
            if (!mute && target.gainDb) monitorText+="  +"+String(target.gainDb)+" dB";
            if (!mute && !m.mutes.empty()) monitorText+="   /   "+String(m.mutes.size())+" muted";
            player.listenToPart(target,mute);
        }
        repaint();
    }
    void togglePart(int id,bool mute=false) {
        if (!stage.songParts.visible(id-1)) return;
        focusPart=-1;
        stage.following.clear();
        stage.pinned.reset();
        currentId=id;
        manualSelection=true;
        stage.monitor.toggle(id-1,mute);
        applyMonitor();
    }
    void clearSelection() {
        focusPart=-1; stage.following.clear(); stage.pinned.reset(); currentId=0; manualSelection=false; listed.clear();
    }
    void loadAudio(const File& file) {
        auto error=player.open(file);
        if (error.isNotEmpty()) showError(error); else { openCorrections(file); showFindings=false; percussion.fullMix(); clearSelection(); }
    }
    void choose(bool preset,bool write) {
        chooser=std::make_unique<FileChooser>(write?"Save experimental preset":preset?"Open experimental preset":"Open stereo audio",
                    File{},preset?"*.json":"*.wav;*.wave;*.aif;*.aiff;*.aifc;*.mp3");
        int mode=write ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting : FileBrowserComponent::openMode;
        chooser->launchAsync(mode | FileBrowserComponent::canSelectFiles,[safe=Component::SafePointer<MainView>(this),preset,write](const FileChooser& fc) {
            if (!safe) return;
            auto f=fc.getResult(); if (f==File{}) return;
            if (!preset) {safe->loadAudio(f); return;}
            if (write) {
                if (!f.withFileExtension("json").replaceWithText(JSON::toString(safe->controls.preset())))
                    safe->showError("Could not write this preset.");
            } else safe->applyPreset(JSON::parse(f));
        });
    }
    Theme theme;
    Playback player;
    Stage stage;
    StableParts stable;
    PartsPanel panel{stage.songParts};
    TextButton partsTab{"Parts"},inspectTab{"Inspector"};
    bool partsOpen=true;
    File correctionFile,sourceFile;
    String recordingKey="reference";
    uint64_t revision=0;
    PercussionView percussion{player};
    TextButton findPart{"Scanning..."},editParts{"Search list..."},namePart{"Name..."};
    TextButton percussionButton{"Find percussion"};
    TextButton solo{"Solo part"};
    String monitorText;
    stage::Config config;
    stage::SceneSettings sceneSettings, lastSceneSettings;
    Slider sensitivity;
    float trimMs{};
    Controls controls; Viewport viewport;
    TextButton open{"Open file..."},play{"Play"},restart{"Restart"},tab{"Controls"},save{"Save..."},recall{"Load..."},reset{"Reset"},
               reference{"Reference mix"};
    Slider timeline; ComboBox selector,viewMenu,positionMenu;
    Rectangle<int> sidebar,view,transport;
    static constexpr int autoSelect=std::numeric_limits<int>::max();
    bool manualSelection{},selectionMissing{},dragging{},settings{},loadingPreset{};
    uint64_t trackGeneration{};
    static constexpr int surveyBox=autoSelect-1;
    bool showFindings=false;
    int focusPart=-1;
    int currentId{},lagMs{},lastTimeTick{-1},lastLookahead{-1},lastFft{-1};
    bool lastPlaying{};
    Mapping lastMapping;
    String lastTitle,lastDeviceError;
    std::vector<int> listed;
    var defaults;
    std::unique_ptr<FileChooser> chooser;
    std::unique_ptr<partfiles::ExportWindow> exporter;
};

class Window final : public DocumentWindow {
public:
    explicit Window(const File& initial) : DocumentWindow("Soundstage",ink::background,allButtons) {
        setUsingNativeTitleBar(true);
        setContentOwned(new MainView(initial),true);
        setResizable(true,false); setResizeLimits(820,580,2600,1700);
        centreWithSize(getWidth(),getHeight()); setVisible(true);
    }
    void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
};
class App final : public JUCEApplication {
public:
    const String getApplicationName() override {return "Soundstage";}
    const String getApplicationVersion() override {return SOUNDSTAGE_VERSION;}
    void initialise(const String&) override {
        auto args=getCommandLineParameterArray();
        window=std::make_unique<Window>(args.isEmpty()?File{}:File::getCurrentWorkingDirectory().getChildFile(args[0]));
    }
    void shutdown() override {window.reset();}
private:
    std::unique_ptr<Window> window;
};
}
START_JUCE_APPLICATION(App)
