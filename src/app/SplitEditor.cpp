#include "PartsPanel.h"
#include "Playback.h"
#include "SplitPreview.h"
#include <cmath>
#include <future>

using namespace juce;
namespace {
using Axis=SongParts::Axis;
using Suggestion=SplitPreview::Profile::Suggestion;
const Colour amber{0xffedbd79};
String timeText(double seconds) {
    const auto n=int(seconds);
    return String(n/60)+":"+String(n%60).paddedLeft('0',2);
}
String positionText(float value,bool hz) {
    if (hz) return String(roundToInt(value))+" Hz";
    const float percent=std::abs(value)*100;
    return percent<.05f ? "Centre" : String(percent,1)+"% "+(value<0 ? "left" : "right");
}

// The histogram itself is the control. Keyboard and pointer gestures both
// move the same boundary, in octaves for frequency or linearly for pan.
class Divider final : public Slider {
public:
    Divider() {
        setTextBoxStyle(NoTextBox,false,0,0);
        setScrollWheelEnabled(false);
        setMouseCursor(MouseCursor::LeftRightResizeCursor);
        setName("Split point");
        textFromValueFunction=[this](double value){return positionText(float(value),hz);};
    }
    void configure(bool frequency,const SplitPreview::Profile& profile,SongParts::Cut range,Suggestion suggestion) {
        hz=frequency;
        const double a=scale(suggestion.low),b=scale(suggestion.high);
        span=(b-a)*1.08;
        origin=a-.04*(b-a);
        setRange(range.low,range.high);
        setValue(suggestion.point,dontSendNotification);
        heights.fill(0);
        for (const auto& [v,column]:profile.columns) {
            const int i=std::clamp(int(valueToProportionOfLength(v)*heights.size()),0,int(heights.size()-1));
            heights[size_t(i)]+=column.power;
        }
        const float peak=*std::max_element(heights.begin(),heights.end());
        if (peak>0) for (auto& h:heights) h=std::pow(h/peak,.4f);
        repaint();
    }
    double valueToProportionOfLength(double v) override {return (scale(v)-origin)/span;}
    double proportionOfLengthToValue(double p) override {
        const double x=origin+span*p;
        return std::clamp(hz ? std::exp2(x) : x,getMinimum(),getMaximum());
    }
    void paint(Graphics& g) override {
        const auto box=getLocalBounds().toFloat().reduced(.5f);
        g.setColour(ink::background); g.fillRoundedRectangle(box,6);
        const float x=getPositionOfValue(getValue());
        const float left=getPositionOfValue(getMinimum()),right=getPositionOfValue(getMaximum());
        const float width=(right-left)/float(valueToProportionOfLength(getMaximum())-valueToProportionOfLength(getMinimum()));
        const float start=left-width*float(valueToProportionOfLength(getMinimum()));
        const float step=width/heights.size();
        const float base=box.getBottom()-10;
        for (int i=0;i<int(heights.size());++i) {
            const float px=start+i*step,h=heights[size_t(i)]*(base-20);
            if (h<=0) continue;
            g.setColour((px+step*.5f<x ? ink::mint : amber).withAlpha(.94f));
            g.fillRoundedRectangle(px,base-h,step-1,h,1.f);
        }
        g.setColour(ink::line); g.drawHorizontalLine(int(base)+2,start,start+width);
        g.setColour(ink::muted); g.drawHorizontalLine(int(base)+2,left,right);
        g.setColour(ink::paper); g.fillRect(x-1,box.getY()+6,2.f,box.getHeight()-10);
        g.fillRoundedRectangle(x-7,4,14,10,3);
        if (hasKeyboardFocus(true)) {
            g.setColour(ink::mint); g.drawRoundedRectangle(box,6,1);
        }
    }
private:
    double scale(double v) const {return hz ? std::log2(std::max(1.,v)) : v;}
    std::array<float,100> heights{};
    bool hz=false;
    double origin{},span=1;
};

class SplitEditor final : public Component,private Timer {
public:
    SplitEditor(Component& parent,Playback& p,const SongParts& model,int i,std::function<void(Axis,float)> fn)
        : owner(&parent),player(p),parts(model),slot(i),commit(std::move(fn)),
          title("Split "+model.name(i)),example(model.passage(i)->sample/p.sampleRate()),playhead(p.position()),
          limits{model.cuts(i,Axis::frequency),model.cuts(i,Axis::pan)} {
        for (auto* child:std::initializer_list<Component*>{&source,&frequency,&pan,&reset,&divider,&whole,&a,&b,&pause,&apply,&cancel})
            addAndMakeVisible(*child);
        source.addItem("Part example    "+timeText(example),1);
        source.addItem("Playhead    "+timeText(playhead),2);
        source.setSelectedId(1,dontSendNotification);
        source.setScrollWheelEnabled(false);
        source.onChange=[this]{load();};
        for (auto* button:{&frequency,&pan,&whole,&a,&b}) {
            button->setColour(TextButton::buttonOnColourId,button==&b ? amber : button==&a ? ink::mint : Colour(0xffc7dae4));
            button->setColour(TextButton::textColourOnId,ink::background);
        }
        apply.setColour(TextButton::buttonColourId,ink::mint);
        apply.setColour(TextButton::textColourOffId,ink::background);
        frequency.onClick=[this]{choose(0);};
        pan.onClick=[this]{choose(1);};
        reset.setTooltip("Go back to the initial split for this loop");
        reset.onClick=[this]{choose(preferred);};
        whole.onClick=[this]{listen(0);};
        a.onClick=[this]{listen(1);};
        b.onClick=[this]{listen(2);};
        pause.onClick=[this]{listen(playing ? -1 : track);};
        divider.onValueChange=[this]{changed();};
        cancel.onClick=[this]{close();};
        apply.onClick=[this]{
            if (owner && ready && pair.audible()) commit(axis(),float(divider.getValue()));
            close();
        };
        setSize(544,452);
        load();
        startTimerHz(30);
    }
    ~SplitEditor() override {
        stopTimer();
        if (owner) player.endPreview();
    }
    void resized() override {
        source.setBounds(317,16,205,30);
        frequency.setBounds(22,82,134,31);
        pan.setBounds(162,82,150,31);
        reset.setBounds(374,82,148,31);
        divider.setBounds(22,151,500,102);
        whole.setBounds(22,290,111,36);
        a.setBounds(139,290,146,36);
        b.setBounds(291,290,146,36);
        pause.setBounds(443,290,79,36);
        cancel.setBounds(285,401,90,33);
        apply.setBounds(382,401,140,33);
    }
    bool keyPressed(const KeyPress& key) override {
        if (key.getKeyCode()==KeyPress::spaceKey && pause.isEnabled()) {
            listen(playing ? -1 : track); return true;
        }
        return false;
    }
    void paint(Graphics& g) override {
        g.fillAll(ink::panel);
        auto text=[&](String s,float x,float y,float width,Colour colour,int flags=Justification::centredLeft,bool bold=false) {
            ink::text(g,s,{x,y,width,24},14,colour,flags,bold);
        };
        ink::text(g,title,{22,15,285,32},21,ink::paper,Justification::centredLeft,true);
        text("The scan groups frequencies that move together at similar stereo positions.",22,47,500,ink::muted);
        if (!clip) {
            text(error.isEmpty() ? "Measuring the solo..." : error,22,191,500,ink::paper,Justification::centred);
            return;
        }
        const bool hz=axis()==Axis::frequency;
        const auto& suggestion=choices[mode];
        const bool custom=float(divider.getValue())!=suggestion.point;
        String explanation=custom ? "Custom split. Drag the line to adjust." :
            suggestion.clear() ? "Suggested gap. Drag the line to adjust." : "No clear gap. This may divide one instrument.";
        text(explanation,22,120,350,suggestion.clear() || custom ? ink::paper : amber);
        text(positionText(float(divider.getValue()),hz),372,120,150,ink::paper,Justification::centredRight,true);
        text(sideA,22,255,244,ink::mint,Justification::centredLeft,true);
        text(sideB,278,255,244,amber,Justification::centredRight,true);
        g.setColour(ink::line); g.fillRoundedRectangle(22,338,500,3,1);
        if (owner) {
            const float fraction=float(player.previewPosition())/clip->input.getNumSamples();
            g.setColour(track==2 ? amber : ink::mint); g.fillRoundedRectangle(22,338,500*fraction,3,1);
        }
        const auto range=timeText(clip->start)+" - "+timeText(clip->start+clip->input.getNumSamples()/clip->rate);
        String note=ready ? "Switch between solos. Buttons show the energy share." : "Preparing A and B...";
        if (ready && !pair.audible()) note="One side is nearly silent. Move the line or try another loop.";
        if (owner && player.deviceError().isNotEmpty()) note="Stereo output unavailable.";
        text(range,22,346,115,ink::paper);
        text(note,136,346,386,ready && !pair.audible() ? amber : ink::muted,Justification::centredRight);
        g.setColour(ink::line); g.drawHorizontalLine(383,22,522);
        text("Creates two parts for the whole song.",22,405,260,ink::muted);
    }
private:
    SafePointer<Component> owner;
    Playback& player;
    const SongParts& parts;
    const int slot;
    std::function<void(Axis,float)> commit;
    String title,error,sideA,sideB;
    const double example,playhead;
    const std::array<std::optional<SongParts::Cut>,2> limits;
    std::array<Suggestion,2> choices;
    ComboBox source;
    TextButton frequency{"Frequency"},pan{"Stereo position"},reset{"Reset split"};
    Divider divider;
    TextButton whole{"Original"},a{"Hear A"},b{"Hear B"},pause{"Play"},apply{"Keep split"},cancel{"Cancel"};
    int mode=0,preferred=0,track=0;
    bool playing=false,ready=false;
    std::shared_ptr<SplitPreview> clip;
    SplitPreview::Pair pair;
    std::future<std::shared_ptr<SplitPreview>> loading;
    std::future<SplitPreview::Pair> rendering;
    bool pending=false;
    double renderAfter{};
    Axis axis() const {return mode==0 ? Axis::frequency : Axis::pan;}
    void load() {
        if (!owner) return;
        player.preview({},true);
        playing=false; track=0; ready=false; pending=false;
        clip.reset(); pair={}; error.clear();
        source.setEnabled(false); divider.setVisible(false);
        for (auto* button:{&frequency,&pan,&reset,&whole,&a,&b,&pause,&apply}) button->setEnabled(false);
        displayPlayback();
        const double start=(source.getSelectedId()==1 ? example : playhead)-1.;
        loading=std::async(std::launch::async,
            [reader=player.exportReader(),rate=player.previewRate(),start,target=parts.target(slot)]() mutable {
                return SplitPreview::load(std::move(reader),rate,start,target);
            });
        repaint();
    }
    void choose(int index) {
        if (!clip || !limits[index]) return;
        mode=index;
        frequency.setToggleState(mode==0,dontSendNotification);
        pan.setToggleState(mode==1,dontSendNotification);
        divider.configure(mode==0,mode==0 ? clip->frequency : clip->pan,*limits[mode],choices[mode]);
        changed();
    }
    String description(bool lower) const {
        const bool hz=axis()==Axis::frequency;
        const auto& columns=(hz ? clip->frequency : clip->pan).columns;
        float power=0,weighted=0,peak=0,peakHz=0;
        for (auto& [x,column]:columns) {
            if ((x<divider.getValue())!=lower) continue;
            power+=column.power;
            weighted+=x*column.power;
            if (column.power>peak) {peak=column.power; peakHz=x;}
        }
        const String name=lower ? "A    " : "B    ";
        if (power<=0) return name+"No energy here";
        if (hz) return name+(lower ? "Lower" : "Higher")+"    /    Peak "+positionText(peakHz,true);
        return name+"Average position    "+positionText(weighted/power,false);
    }
    void changed() {
        if (!clip) return;
        sideA=description(true);
        sideB=description(false);
        ready=false;
        apply.setEnabled(false);
        pending=true;
        renderAfter=Time::getMillisecondCounterHiRes()+(divider.isMouseButtonDown() ? 65 : 0);
        a.setEnabled(false); b.setEnabled(false);
        a.setButtonText("Hear A"); b.setButtonText("Hear B");
        repaint();
    }
    void displayPlayback() {
        whole.setToggleState(playing && track==0,dontSendNotification);
        a.setToggleState(playing && track==1,dontSendNotification);
        b.setToggleState(playing && track==2,dontSendNotification);
        pause.setButtonText(playing ? "Pause" : "Play");
    }
    void listen(int which) {
        if (!owner || !clip) return;
        if (which>0 && !ready) return;
        playing=which>=0;
        if (playing) track=which;
        player.preview(!playing ? nullptr : track==0 ? clip->original : track==1 ? pair.a : pair.b);
        displayPlayback();
    }
    void showPair() {
        ready=true;
        const double total=pair.powerA+pair.powerB;
        auto label=[&](String name,double power) {
            if (total<1.e-11) return name+"    Silent";
            return name+"    "+String(100*power/total,1)+"%";
        };
        a.setButtonText(label("Hear A",pair.powerA)); b.setButtonText(label("Hear B",pair.powerB));
        a.setEnabled(true); b.setEnabled(true); apply.setEnabled(pair.audible());
        if (playing) listen(track);
        repaint();
    }
    void timerCallback() override {
        using namespace std::chrono_literals;
        if (!owner) {stopTimer(); close(); return;}
        if (rendering.valid() && rendering.wait_for(0s)==std::future_status::ready) {
            auto rendered=rendering.get();
            if (!pending && clip) {pair=std::move(rendered); showPair();}
        }
        if (loading.valid() && loading.wait_for(0s)==std::future_status::ready) {
            clip=loading.get();
            source.setEnabled(true);
            if (!clip) {error="Could not read the recording. Reopen the song and try again."; repaint(); return;}
            if (limits[0]) choices[0]=clip->frequency.suggest(Axis::frequency,*limits[0]);
            if (limits[1]) choices[1]=clip->pan.suggest(Axis::pan,*limits[1]);
            preferred=!limits[0] || (limits[1] && choices[1].score>choices[0].score) ? 1 : 0;
            frequency.setEnabled(bool(limits[0])); pan.setEnabled(bool(limits[1]));
            whole.setEnabled(true); pause.setEnabled(true); reset.setEnabled(true);
            divider.setVisible(true);
            choose(preferred);
        }
        if (clip && clip->rate!=player.previewRate()) {load(); return;}
        if (pending && !rendering.valid() && Time::getMillisecondCounterHiRes()>=renderAfter) {
            pending=false;
            auto targets=parts.previewSplit(slot,axis(),float(divider.getValue()));
            rendering=std::async(std::launch::async,[audio=clip,targets=std::move(targets)]{return audio->render(targets);});
        }
        if (playing) repaint(22,337,500,6);
    }
    void close() {if (auto* w=findParentComponentOfClass<DialogWindow>()) w->exitModalState();}
};
}

void PartsPanel::splitDialog(Component& owner,Playback& player,const SongParts& parts,int slot,
                             std::function<void(SongParts::Axis,float)> commit) {
    if (!parts.cuts(slot,SongParts::Axis::frequency) && !parts.cuts(slot,SongParts::Axis::pan)) {
        AlertWindow::showMessageBoxAsync(AlertWindow::InfoIcon,"No clear split",
            "The scan found too little spread in frequency or stereo position to make two audible parts.");
        return;
    }
    DialogWindow::LaunchOptions window;
    window.dialogTitle="Split part"; window.dialogBackgroundColour=ink::panel;
    window.content.setOwned(new SplitEditor(owner,player,parts,slot,std::move(commit)));
    window.componentToCentreAround=&owner; window.useNativeTitleBar=true; window.resizable=false;
    window.launchAsync();
}
