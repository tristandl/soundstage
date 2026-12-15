#include "PercussionView.h"
#include <cmath>

using namespace juce;
PercussionView::PercussionView(Playback& p) : playback(p) {
    band.setName("Percussion frequency band");
    for (auto range : stage::percussionBands)
        band.addItem(String(range.low/1000)+" - "+String(range.high/1000)+" kHz",band.getNumItems()+1);
    band.setSelectedId(2,dontSendNotification);
    band.setScrollWheelEnabled(false);
    band.onChange=[this]{listen(channel);};
    addAndMakeVisible(band);
    for (auto* b : {&mix,&left,&right,&sides}) {
        addAndMakeVisible(*b);
        b->setColour(TextButton::buttonOnColourId,ink::mint);
        b->setColour(TextButton::textColourOnId,ink::background);
    }
    mix.onClick=[this]{fullMix();};
    left.onClick=[this]{listen(0);}; right.onClick=[this]{listen(1);};
    sides.onClick=[this]{listen(2);};
    fullMix();
}
void PercussionView::listen(int selected) {
    const int index=band.getSelectedId()-1;
    const bool available=stage::percussionBands[index].low<playback.monitorRate()*.49;
    channel=available ? selected : -1;
    playback.listenToBand(index,channel);
    mix.setToggleState(channel<0,dontSendNotification);
    left.setToggleState(channel==0,dontSendNotification);
    right.setToggleState(channel==1,dontSendNotification);
    sides.setToggleState(channel==2,dontSendNotification);
    repaint();
}
void PercussionView::fullMix() { listen(-1); }
void PercussionView::update(std::int64_t sample) {
    picture=sample; rate=playback.sampleRate();
    mix.setToggleState(channel<0 && !playback.monitoringParts(),dontSendNotification);
    const auto limit=playback.monitorRate()*.49;
    for (size_t i=0;i<stage::percussionBands.size();++i)
        band.setItemEnabled(int(i+1),stage::percussionBands[i].low<limit);
    if (stage::percussionBands[band.getSelectedId()-1].low>=limit && stage::percussionBands.front().low<limit)
        band.setSelectedId(1,sendNotificationSync);
    bool available=stage::percussionBands.front().low<limit;
    if (!available && channel>=0) fullMix();
    left.setEnabled(available); right.setEnabled(available); sides.setEnabled(available);
    playback.percussionHistory(history,picture);
    repaint();
}
void PercussionView::resized() {
    auto head=getLocalBounds().reduced(10,4).removeFromTop(26);
    sides.setBounds(head.removeFromRight(72)); head.removeFromRight(4);
    right.setBounds(head.removeFromRight(70)); head.removeFromRight(4);
    left.setBounds(head.removeFromRight(70)); head.removeFromRight(4);
    mix.setBounds(head.removeFromRight(66)); head.removeFromRight(8);
    band.setBounds(head.removeFromRight(114));
}
void PercussionView::paint(Graphics& g) {
    auto area=getLocalBounds().toFloat();
    g.setColour(ink::panel); g.fillRoundedRectangle(area,7);
    ink::text(g,"Percussion",area.reduced(12,4).withHeight(25),15,ink::paper,Justification::centredLeft,true);
    auto plot=area.withTrimmedLeft(48).withTrimmedRight(14).withTrimmedTop(37).withTrimmedBottom(20);
    auto xAt=[&](std::int64_t t){return plot.getRight()+float((t-picture)/std::max(1.,2*rate))*plot.getWidth();};
    for (int i=0;i<=4;++i) {
        float x=plot.getX()+i*plot.getWidth()/4;
        g.setColour(ink::line); g.drawVerticalLine(roundToInt(x),plot.getY(),plot.getBottom());
    }
    ink::text(g,"2 s ago",plot.withY(plot.getBottom()+1).withHeight(17),11,ink::muted);
    ink::text(g,"Now",plot.withY(plot.getBottom()+1).withHeight(17),11,ink::muted,Justification::centredRight);
    ink::text(g,juce::String::fromUTF8("Sides = (left − right) / 2"),plot.withY(plot.getBottom()+1).withHeight(17),11,ink::muted,Justification::centred);
    if (rate>0 && stage::percussionBands.front().low>=playback.monitorRate()*.49) {
        ink::text(g,"Treble bands unavailable at this sample rate",plot,13,ink::muted,Justification::centred); return;
    }
    const int selectedBand=band.getSelectedId()-1;
    for (int ch=0;ch<3;++ch) {
        const auto colour=ch==0 ? ink::mint : ch==1 ? Colour(0xffedbd79) : Colour(0xffb6a4e6);
        const float h=plot.getHeight()/3;
        const float top=plot.getY()+ch*h, bottom=top+h-2;
        ink::text(g,ch==0?"Left":ch==1?"Right":"Sides",{8,top,35,h},13,colour,Justification::centredRight);
        g.setColour(ink::line); g.drawHorizontalLine(roundToInt(bottom),plot.getX(),plot.getRight());
        Path trace;
        bool first=true;
        const float emphasis=channel<0 || channel==ch ? 1.f : .5f;
        for (const auto& point : history) {
            const float xFlux=xAt(point.fluxSample);
            if (xFlux>=plot.getX() && xFlux<=plot.getRight()) {
                const float rise=std::clamp((point.flux[selectedBand][ch]-.10f)/.82f,0.f,1.f);
                if (rise>.03f) {
                    g.setColour(colour.withAlpha(emphasis*(.35f+.65f*rise)));
                    g.drawLine(xFlux,bottom-h*.46f*rise,xFlux,bottom,2.f);
                }
            }
            const float x=xAt(point.sample);
            if (x<plot.getX() || x>plot.getRight()) continue;
            const float db=10*std::log10(std::max(point.power[selectedBand][ch],1e-10f));
            const float y=bottom-std::clamp((db+72)/54.f,0.f,1.f)*(h-7);
            if (first) { trace.startNewSubPath(x,y); first=false; }
            else trace.lineTo(x,y);
        }
        g.setColour(colour.withAlpha(channel<0 || channel==ch ? .95f : .45f));
        g.strokePath(trace,PathStrokeType(1.6f));
    }
}
