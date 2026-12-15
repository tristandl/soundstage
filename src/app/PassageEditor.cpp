#include "PartsPanel.h"
#include "PassageTime.h"
#include "Playback.h"
#include "SplitPreview.h"
#include <algorithm>
#include <cmath>
#include <future>

using namespace juce;
namespace {
using Span=SongParts::Span;
using Commit=std::function<void(int,Span,String)>;
using passage::stamp;
using passage::parseTime;

// The listening loop stays in context while a smaller passage is marked.
// Render the proposed layout using the same masks as a committed edit.
class PassageEditor final : public Component,private Timer {
    struct Preview {
        std::array<Playback::Loop,3> tracks;
        std::array<float,256> peaks{};
    };
    SafePointer<Component> owner;
    Playback& player;
    const SongParts& parts;
    const int slot;
    const double here,duration,length;
    double loopStart{},rate{},renderAfter{},anchor{};
    Span range;
    Commit commit;
    ComboBox destination;
    TextEditor name,start,end;
    TextButton around{"4 s here"},intro{"Start to here"},outro{"Here to end"};
    TextButton hearStart{"Hear start"},hearEnd{"Hear end"},source{"Source"},before{"Before"},after{"After"},pause{"Pause"};
    TextButton cancel{"Cancel"},apply{"Assign passage"};
    String error;
    const Rectangle<int> wave{22,196,512,70};
    std::future<Preview> rendering;
    Preview preview;
    int track=0;
    bool playing=false,pending=false,dragging=false;

    int target() const {return destination.getSelectedId()-2;}
    void setRange(double a,double b) {
        start.setText(stamp(a),false);
        end.setText(stamp(b),false);
        changed();
    }
    void centre(double t) { loopStart=std::clamp(t-length*.5,0.,duration-length); }
    void changed() {
        range={parseTime(start.getText()),parseTime(end.getText())};
        if (range.end==parseTime(stamp(duration))) range.end=duration;
        error.clear();
        if (range.start<0 || range.end<0 || range.end>duration)
            error="Use seconds or m:ss.sss within the recording.";
        else if (range.end-range.start<.05) error="Select at least 0.05 seconds, with the start before the end.";
        else if (range.start==0 && range.end==duration) error="Use Merge for the whole song, or select a shorter passage.";
        else if (!parts.overlaps(slot,range)) error="This part has already moved out of that passage.";
        const bool create=destination.getSelectedId()==1;
        name.setVisible(create);
        destination.setSize(create ? 220 : 422,32);
        apply.setEnabled(error.isEmpty() && destination.getSelectedId()>0 && (!create || name.getText().trim().isNotEmpty()));
        hearStart.setEnabled(error.isEmpty());
        hearEnd.setEnabled(error.isEmpty());
        if (owner) player.preview({},true);
        for (auto* b:{&source,&before,&after,&pause}) b->setEnabled(false);
        if (target()<0) track=0;
        pending=true;
        renderAfter=Time::getMillisecondCounterHiRes()+100;
        repaint();
    }
    void render() {
        pending=false;
        // Wait for the user to finish typing before moving the loop.
        if (error.isEmpty() && (range.end<=loopStart || range.start>=loopStart+length)) centre(range.start);
        rate=player.previewRate();
        auto original=parts.target(slot);
        SongParts::Targets comparison;
        const bool compare=target()>=0 && error.isEmpty();
        if (compare) {
            auto trial=parts;
            trial.assign(slot,target(),range,duration);
            comparison={parts.target(target()),trial.target(target())};
            // Match the listening boost so a louder preview cannot win by default.
            comparison[0].gainDb=comparison[1].gainDb;
        }
        rendering=std::async(std::launch::async,
            [reader=player.exportReader(),hz=rate,t=loopStart,original=std::move(original),
             pair=std::move(comparison),compare]() mutable {
                Preview result;
                if (auto clip=SplitPreview::load(std::move(reader),hz,t,original)) {
                    result.tracks[0]=clip->original;
                    const int n=clip->input.getNumSamples();
                    for (int i=0;i<n;++i) {
                        auto& peak=result.peaks[size_t(double(i)*result.peaks.size()/n)];
                        for (int ch=0;ch<2;++ch) peak=std::max(peak,std::abs(clip->original->getSample(ch,i)));
                    }
                    if (compare) {
                        const auto audio=clip->render(pair);
                        result.tracks[1]=audio.a;
                        result.tracks[2]=audio.b;
                    }
                }
                return result;
            });
    }
    void listen(int which) {
        if (!owner) return;
        playing=which>=0;
        if (playing) track=which;
        player.preview(playing ? preview.tracks[size_t(track)] : nullptr);
        pause.setButtonText(playing ? "Pause" : "Play");
        source.setToggleState(playing && track==0,dontSendNotification);
        before.setToggleState(playing && track==1,dontSendNotification);
        after.setToggleState(playing && track==2,dontSendNotification);
        repaint();
    }
    void timerCallback() override {
        using namespace std::chrono_literals;
        if (!owner) {close(); return;}
        if (rendering.valid() && rendering.wait_for(0s)==std::future_status::ready) {
            auto result=rendering.get();
            if (!pending) {
                preview=std::move(result);
                source.setEnabled(bool(preview.tracks[0])); pause.setEnabled(source.isEnabled());
                before.setEnabled(bool(preview.tracks[1])); after.setEnabled(before.isEnabled());
                if (!source.isEnabled()) error="Could not preview the recording.";
                if (!preview.tracks[size_t(track)]) track=0;
                listen(playing && source.isEnabled() ? track : -1);
            }
        }
        if (!pending && rate!=player.previewRate()) changed();
        if (pending && !dragging && !rendering.valid() && Time::getMillisecondCounterHiRes()>=renderAfter) render();
        if (playing) repaint(wave);
    }
    void close() { if (auto* w=findParentComponentOfClass<DialogWindow>()) w->exitModalState(); }
    double songTime(int x) const {
        return loopStart+length*std::clamp(double(x-wave.getX())/wave.getWidth(),0.,1.);
    }
public:
    PassageEditor(Component& parent,Playback& p,const SongParts& map,int i,Commit fn):
        owner(&parent),player(p),parts(map),slot(i),here(p.audiblePosition()),duration(p.duration()),
        length(std::min(duration,SplitPreview::seconds)),commit(std::move(fn)) {
        player.preview({},true);
        for (auto* c:std::initializer_list<Component*>{&destination,&name,&start,&end,&around,&intro,&outro,
              &hearStart,&hearEnd,&source,&before,&after,&pause,&cancel,&apply}) addAndMakeVisible(*c);
        destination.setName("Assign to");
        destination.setScrollWheelEnabled(false);
        destination.setTextWhenNothingSelected("Choose a part...");
        for (int j=0;j<parts.size();++j) if (j!=slot && parts.visible(j)) destination.addItem(parts.label(j),j+2);
        destination.addSeparator();
        destination.addItem("New part...",1);
        destination.onChange=[this]{changed();};
        name.setName("New part name");
        name.setInputRestrictions(80);
        name.setTextToShowWhenEmpty("New part name",ink::muted);
        name.onTextChange=[this]{apply.setEnabled(error.isEmpty() && name.getText().trim().isNotEmpty());};
        start.setName("Start time"); end.setName("End time");
        for (auto* field:{&start,&end}) {
            field->setInputRestrictions(14,"0123456789:.");
            field->setSelectAllWhenFocused(true);
            field->onTextChange=[this]{changed();};
        }
        if (duration==length) around.setButtonText("Here");
        around.onClick=[this]{
            centre(here);
            if (duration==length) {
                const auto a=std::clamp(here-duration*.25,0.,duration*.5);
                setRange(a,a+duration*.5);
            } else setRange(loopStart,loopStart+length);
        };
        intro.onClick=[this]{centre(here); setRange(0,here);};
        outro.onClick=[this]{centre(here); setRange(here,duration);};
        intro.setEnabled(here>=.05 && here<duration);
        outro.setEnabled(here>0 && duration-here>=.05);
        hearStart.onClick=[this]{centre(range.start); playing=true; changed();};
        hearEnd.onClick=[this]{centre(range.end); playing=true; changed();};
        source.onClick=[this]{listen(0);};
        before.onClick=[this]{listen(1);};
        after.onClick=[this]{listen(2);};
        pause.onClick=[this]{listen(playing ? -1 : track);};
        for (auto* button:{&source,&before,&after}) {
            button->setColour(TextButton::buttonOnColourId,ink::mint);
            button->setColour(TextButton::textColourOnId,ink::background);
        }
        apply.setColour(TextButton::buttonColourId,ink::mint);
        apply.setColour(TextButton::textColourOffId,ink::background);
        cancel.onClick=[this]{close();};
        apply.onClick=[this]{
            if (owner && apply.isEnabled()) commit(target(),range,name.getText());
            close();
        };
        setSize(556,450);
        around.onClick();
        startTimerHz(30);
    }
    ~PassageEditor() override {
        stopTimer();
        if (owner) player.endPreview();
    }
    void resized() override {
        destination.setBounds(112,61,422,32);
        name.setBounds(340,61,194,32);
        start.setBounds(22,127,94,31);
        end.setBounds(124,127,94,31);
        around.setBounds(231,127,83,31);
        intro.setBounds(320,127,104,31);
        outro.setBounds(430,127,104,31);
        hearStart.setBounds(22,274,94,28);
        hearEnd.setBounds(124,274,94,28);
        source.setBounds(22,339,112,34);
        before.setBounds(142,339,140,34);
        after.setBounds(290,339,140,34);
        pause.setBounds(438,339,96,34);
        cancel.setBounds(292,398,92,32);
        apply.setBounds(392,398,142,32);
    }
    void mouseDown(const MouseEvent& event) override {
        if (!wave.contains(event.getPosition())) return;
        dragging=true;
        anchor=songTime(event.x);
    }
    void mouseDrag(const MouseEvent& event) override {
        if (!dragging) return;
        const auto t=songTime(event.x);
        if (std::abs(t-anchor)>=.05) setRange(std::min(t,anchor),std::max(t,anchor));
    }
    void mouseUp(const MouseEvent&) override {dragging=false;}
    bool keyPressed(const KeyPress& key) override {
        if (key.getKeyCode()!=KeyPress::spaceKey || !pause.isEnabled()) return false;
        listen(playing ? -1 : track);
        return true;
    }
    void paint(Graphics& g) override {
        g.fillAll(ink::panel);
        if (!owner) return;
        auto text=[&](String s,int x,int y,int w,Colour c,int align=Justification::centredLeft) {
            ink::text(g,s,{float(x),float(y),float(w),22},14,c,align);
        };
        ink::text(g,"Assign "+parts.label(slot),{22,16,340,30},21,ink::paper,Justification::centredLeft,true);
        text("Playhead   "+stamp(here),348,21,186,ink::mint,Justification::centredRight);
        text("Move to",22,66,88,ink::paper);
        text("Start",22,101,90,ink::muted); text("End",124,101,90,ink::muted);
        text("Drag across the source waveform to select a shorter passage.",22,168,512,ink::muted);
        g.setColour(ink::background); g.fillRoundedRectangle(wave.toFloat(),4);
        const auto x=[&](double t){return wave.getX()+float(std::clamp((t-loopStart)/length,0.,1.)*wave.getWidth());};
        const auto l=x(range.start),r=x(range.end);
        if (r>l) {
            g.setColour(ink::mint.withAlpha(.13f));
            g.fillRect(l,float(wave.getY()),r-l,float(wave.getHeight()));
        }
        const float peak=*std::max_element(preview.peaks.begin(),preview.peaks.end());
        for (size_t i=0;i<preview.peaks.size();++i) {
            const auto h=std::max(1.f,30*preview.peaks[i]/std::max(.000001f,peak));
            const int px=wave.getX()+2*int(i);
            g.setColour(px>=l && px<r ? ink::mint : ink::muted.withAlpha(.5f));
            g.drawVerticalLine(px,wave.getCentreY()-h,wave.getCentreY()+h);
        }
        if (here>=loopStart && here<=loopStart+length) {
            g.setColour(Colour(0xffedbd79)); g.fillRect(x(here),196.f,2.f,70.f);
        }
        if (playing && rate>0 && owner) {
            g.setColour(ink::paper); g.fillRect(x(loopStart+player.previewPosition()/rate),196.f,2.f,70.f);
        }
        text("Loop   "+stamp(loopStart)+" - "+stamp(loopStart+length),225,277,309,ink::muted,Justification::centredRight);
        if (error.isNotEmpty()) text(error,22,310,512,Colour(0xffedbd79));
        else if (target()>=0) text("Compare "+parts.label(target())+" before and after the highlighted move.",22,310,512,ink::paper);
        else text("Move this sound for the selected time only. Other passages stay the same.",22,310,512,ink::paper);
        if (error.isEmpty())
            text("Selection    "+String(range.end-range.start,3)+" seconds",22,403,264,ink::mint);
    }
};
}
void PartsPanel::assignDialog(Component& owner,Playback& player,const SongParts& parts,int slot,Commit fn) {
    if (player.duration()<=0) return;
    DialogWindow::LaunchOptions window;
    window.dialogTitle="Assign passage"; window.dialogBackgroundColour=ink::panel;
    window.content.setOwned(new PassageEditor(owner,player,parts,slot,std::move(fn)));
    window.componentToCentreAround=&owner; window.useNativeTitleBar=true; window.resizable=false;
    window.launchAsync();
}
