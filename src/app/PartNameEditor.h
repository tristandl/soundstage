#pragma once
#include "Stage.h"

// Keep the single-part editor bound to the snapshot that opened it while playback continues.
class PartNameEditor final : public juce::Component {
public:
    using Commit=std::function<void(juce::String)>;
    static void open(juce::Component& owner,const PartNames& parts,int track,
                     const juce::String& current,Commit commit,bool correction=false) {
        auto* editor=new PartNameEditor(parts,track,current,std::move(commit),correction);
        juce::DialogWindow::LaunchOptions window;
        window.dialogTitle=track ? "Name part "+juce::String(track) : "Edit parts in this mix";
        window.dialogBackgroundColour=ink::panel;
        window.content.setOwned(editor);
        window.componentToCentreAround=&owner;
        window.useNativeTitleBar=true; window.resizable=false;
        window.launchAsync();
        editor->input.grabKeyboardFocus();
        if (track) editor->input.selectAll();
    }
private:
    PartNameEditor(const PartNames& parts,int track,const juce::String& current,Commit fn,bool correction)
        : single(track!=0),commit(std::move(fn)) {
        auto names=parts.names();
        addAndMakeVisible(hint); addAndMakeVisible(input); addAndMakeVisible(apply); addAndMakeVisible(cancel);
        hint.setColour(juce::Label::textColourId,ink::paper);
        if (single) {
            hint.setText(correction ? "Name this part in this song. A shared name offers a merge." : "Choose a part or type a new name. This sound becomes its example.",juce::dontSendNotification);
            input.setName("Part name"); input.setText(current,false);
            input.onReturnKey=[this]{save();};
            choose.setTextWhenNothingSelected("Choose..."); choose.setName("Choose a listed part");
            choose.setScrollWheelEnabled(false); choose.addItemList(names,1); choose.setEnabled(!names.isEmpty());
            choose.onChange=[this] {
                input.setText(choose.getText(),false); input.grabKeyboardFocus(); input.selectAll();
                choose.setSelectedId(0,juce::dontSendNotification);
            };
            addAndMakeVisible(choose);
        } else {
            hint.setText("Search for these instruments. To name detected sounds, use the Parts tab.",juce::dontSendNotification);
            input.setName("Parts in this mix"); input.setMultiLine(true); input.setReturnKeyStartsNewLine(true);
            input.setText(names.joinIntoString("\n"),false); input.setSelectAllWhenFocused(false);
            input.setCaretPosition(input.getTotalNumChars());
            input.setTextToShowWhenEmpty("Kick\nLow sabar\nHigh sabar\nLead vocal",ink::muted);
        }
        apply.setButtonText(single ? "Assign name" : "Find these parts"); cancel.setButtonText("Cancel");
        apply.onClick=[this]{save();}; cancel.onClick=[this]{close();};
        setSize(450,single?145:330);
    }
    void save() {
        const auto value=input.getText();
        if (single && (value.trim().isEmpty() || value.containsAnyOf(",\r\n"))) {
            hint.setText("Enter one part name.",juce::dontSendNotification); input.grabKeyboardFocus(); return;
        }
        commit(value); close();
    }
    void resized() override {
        auto area=getLocalBounds().reduced(14);
        hint.setBounds(area.removeFromTop(34)); area.removeFromTop(4);
        auto buttons=area.removeFromBottom(30);
        apply.setBounds(buttons.removeFromRight(125)); buttons.removeFromRight(8);
        cancel.setBounds(buttons.removeFromRight(80)); area.removeFromBottom(12);
        if (single) {
            area=area.removeFromTop(29);
            choose.setBounds(area.removeFromRight(105)); area.removeFromRight(6);
        }
        input.setBounds(area);
    }
    void close() {
        if (auto* w=findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState();
    }
    bool single;
    Commit commit;
    juce::Label hint;
    juce::TextEditor input;
    juce::ComboBox choose;
    juce::TextButton apply,cancel;
};
