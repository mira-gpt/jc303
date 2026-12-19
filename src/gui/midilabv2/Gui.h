#pragma once

#include <JuceHeader.h>
#include "../../JC303.h"
#include "KnobLookAndFeel.h"
#include "ModKnobLookAndFeel.h"
#include "SwitchButton.h"
#include "SwitchStepSeqButton.h"
#include "SequencerStepSelector.h"
#include "StepNoteLabel.h"
#include "../shared/MenuPage.h"
#include "../shared/SeqKeyboard.h"
#include "../shared/SeqNoteKeys.h"

typedef juce::AudioProcessorValueTreeState::SliderAttachment SliderAttachment;
typedef juce::AudioProcessorValueTreeState::ButtonAttachment ButtonAttachment;

//==============================================================================
class JC303Editor  : public juce::AudioProcessorEditor,
                         public juce::Timer
{
public:
    explicit JC303Editor (JC303&, juce::AudioProcessorValueTreeState&);
    ~JC303Editor() override;

    //==============================================================================
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void resized() override;
    void timerCallback() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;
    void focusOfChildComponentChanged (FocusChangeType) override;
    void updateKeyboardForSelectedStep();
    void selectStepFromSelector(int step);

    void setScaleFactor(float scale) override { juce::AudioProcessorEditor::setScaleFactor(1.0f); }

private:
    std::array<bool, SeqNoteKeys::keys.size()> computerNoteHeld {};
    bool spaceHeld = false;
    using KnobAction = std::function<void(juce::Slider&, bool)>;
    juce::Slider* createKnob(const juce::String& knobType, bool useModLookAndFeel = false,
                             const juce::String& label = "", KnobAction rightClick = {});
    juce::Slider* createModKnob(const juce::String& label);
    AssignableSlider* createAssignableSlider(const juce::String& label, juce::Label*& labelOut);
    SwitchButton* createSwitch();
    SequencerStepSelector* createMenuSwitch(SequencerStepSelector::Mode mode, const juce::String& label = "");
    SwitchStepSeqButton* createSwitchStepSeq(SwitchStepSeqButton::Mode mode = SwitchStepSeqButton::Mode::Toggle, SwitchStepSeqButton::Size size = SwitchStepSeqButton::Size::Large);
    juce::Label* createSeqButtonLabel(const juce::String& text);
    juce::Label* createLabel(const juce::String& text);
    void setControlsLayout();
    void selectMenu(int mode);
    static constexpr int panelHeight = 540;
    static constexpr int statusHeight = 24;
    MidiInputStatus303::Lights midiLights {};
    juce::String tempoLabel { "--.-- BPM" };
    juce::Rectangle<int> tempoBounds;

    // This reference is provided as a quick way for your editor to
    // access the processor object that created it.
    JC303& processorRef;

    // Main slider controls
    juce::Slider* waveformSlider;
    juce::Slider* tuningSlider;
    juce::Slider* cutoffFreqSlider;
    juce::Slider* resonanceSlider;
    juce::Slider* envelopModSlider;
    juce::Slider* decaySlider;
    juce::Slider* accentSlider;
    juce::Slider* volumeSlider;
    // MODs
    juce::Slider* normalDecaySlider;
    juce::Slider* accentDecaySlider;
    juce::Slider* feedbackFilterSlider;
    juce::Slider* softAttackSlider;
    juce::Slider* slideTimeSlider;
    juce::Slider* sqrDriverSlider;
    SwitchButton* switchModButton;
    // overdrive
    juce::Slider* overdriveLevelSlider;
    juce::Slider* overdriveDryWetSlider;
    SwitchButton* switchOverdriveButton;
    // generative sequencer
    juce::Slider* seqGenerativeFillSlider;
    juce::Slider* seqGenerativeAccentProbabilitySlider;
    juce::Slider* seqGenerativeSlideProbabilitySlider;
    juce::Slider* seqGenerativeTieProbabilitySlider;
    juce::Slider* numberOfTonesSlider;
    juce::Slider* lowerNoteSlider;
    juce::Slider* rangeNoteSlider;
    SwitchStepSeqButton* seqPlayButton;
    SwitchStepSeqButton* seqGenerateButton;
    SwitchStepSeqButton* seqClearButton;
    SwitchStepSeqButton* seqRecButton;
    SwitchStepSeqButton* seqRestButton;
    juce::Label* seqPlayButtonLabel;
    juce::Label* seqGenerateButtonLabel;
    juce::Label* seqClearButtonLabel;
    juce::Label* seqRecButtonLabel;
    juce::Label* seqRestButtonLabel;
    // generative sequencer new controls
    juce::Slider* seqLengthSlider;
    // LFO controls
    juce::Slider* lfoWaveformSlider;
    juce::Slider* lfoRateSlider;
    juce::Slider* lfoDepthSlider;
    juce::Slider* lfoDestinationSlider;
    // menu navigation controls
    SequencerStepSelector* menuPresetButton;
    SequencerStepSelector* menuOverdriveButton;
    SequencerStepSelector* menuModButton;
    SequencerStepSelector* menuSeqButton;
    SequencerStepSelector* menuPrevButton;
    SequencerStepSelector* menuNextButton;
    SequencerStepSelector* menuDecButton;
    SequencerStepSelector* menuIncButton;
    juce::Slider* menuKnob;
    AssignableSlider* modAssign1;
    AssignableSlider* modAssign2;
    juce::Label* modAssign1Label;
    juce::Label* modAssign2Label;
    int menuMode = 0;
    // sequencer step toggles (note/rest editing), per-step accent and slide/tie toggles,
    // and click-to-select display LEDs
    SwitchButton* seqStepButtons[SEQ303_STEP_MAX];
    StepNoteLabel* seqStepNoteLabels[SEQ303_STEP_MAX];
    SequencerStepSelector* seqAccentButtons[SEQ303_STEP_MAX];
    SequencerStepSelector* seqSlideButtons[SEQ303_STEP_MAX];
    SequencerStepSelector* stepSelectors[SEQ303_STEP_MAX];
    struct PatternButton final : juce::TextButton
    {
        std::function<void (bool)> onHold;
        bool held = false;
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isRightButtonDown()) return juce::TextButton::mouseDown (e);
            held = true;
            onHold (true);
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! held) return juce::TextButton::mouseUp (e);
            held = false;
            onHold (false);
        }
    };
    std::array<PatternButton, PatternText303::rowCount> patternSlots;
    juce::ToggleButton followSlot { "Follow" };
    struct ModifierButton final : juce::TextButton
    {
        using juce::TextButton::TextButton;
        std::function<void (juce::ModifierKeys)> onPress;
        void clicked (const juce::ModifierKeys& mods) override { if (onPress) onPress (mods); }
    };
    ModifierButton transposeUp { "^" }, transposeDown { "v" };
    juce::TextButton numberedSync { "Sync" };
    juce::TextButton quickClock { "Clock: Internal" };
    struct Phones;
    std::shared_ptr<Phones> phones;
    juce::TextButton phonesButton { "Phones" }, phonesMenu { "v" };
    void choosePhones();
    juce::ToggleButton previewPhones { "Pattern preview on headphones" };
    void togglePhones (bool previewChange = false);
    void closePhones();
    void updatePhones();
    std::array<ModifierButton, 4> fromMixxx;
    juce::ComboBox mixxxPart;
    juce::ToggleButton importNext { "Next 1" };
    juce::ToggleButton importGlide { "Glide" }, importAccent { "Auto Accent" };
    ModifierButton fromFurnace { "Copy Furnace" };
    juce::ToggleButton allChannels { "All" };
    juce::Label melodyStatus;
    juce::Component channelStrip;
    juce::Viewport channelView;
    juce::OwnedArray<juce::ToggleButton> channels;
    int importHeight = 0;
    bool wasActive = false;
    int lockedSource = -1;
    int importSource = -1;
    unsigned melodyGeneration = 0, lastWindow = 0;
    bool readingMelody = false, waitingForOne = false;
    void chooseImport (int source, bool right);
    void fetchImport (int source);
    void setChannelCount (int count);
    void requestMelody (bool mixxx, juce::String source);
    void finishMelody (int slots, const juce::String& result);
    juce::Label loopLabel;
    juce::Slider loopLength;
    int selectedStep = 0;
    int visibleSlot = -1;
    void showPatternSlot (int slot);
    juce::String shownPresetBank = currentPresetBank();   // the bank the menu's preset list was built from
    juce::TooltipWindow tooltipWindow { this, 700 };

    // declare the attchaments
    juce::Label* tuningScaleLabel;
    std::unique_ptr<juce::FileChooser> tuningFileChooser;
    juce::TextButton patternMenu { "Patterns" };
    std::unique_ptr<juce::FileChooser> patternChooser;
    void parentHierarchyChanged() override;
    void choosePatterns (bool save);
    void showTuningMenu();
    void chooseTuningFile();

    std::unique_ptr<SliderAttachment> waveformAttachment;
    std::unique_ptr<SliderAttachment> tuningAttachment;
    std::unique_ptr<SliderAttachment> cutoffFreqAttachment;
    std::unique_ptr<SliderAttachment> resonanceAttachment;
    std::unique_ptr<SliderAttachment> envelopModAttachment;
    std::unique_ptr<SliderAttachment> decayAttachment;
    std::unique_ptr<SliderAttachment> accentAttachment;
    std::unique_ptr<SliderAttachment> volumeAttachment;
    // MODs
    std::unique_ptr<SliderAttachment> normalDecayAttachment;
    std::unique_ptr<SliderAttachment> accentDecayAttachment;
    std::unique_ptr<SliderAttachment> feedbackFilterAttachment;
    std::unique_ptr<SliderAttachment> softAttackAttachment;
    std::unique_ptr<SliderAttachment> slideTimeAttachment;
    std::unique_ptr<SliderAttachment> sqrDriverAttachment;
    std::unique_ptr<ButtonAttachment> switchModButtonAttachment;
    // overdrive
    std::unique_ptr<SliderAttachment> overdriveLevelAttachment;
    std::unique_ptr<SliderAttachment> overdriveDryWetAttachment;
    std::unique_ptr<ButtonAttachment> switchOverdriveButtonAttachment;
    // generative sequencer
    std::unique_ptr<SliderAttachment> seqGenerativeFillAttachment;
    std::unique_ptr<SliderAttachment> seqGenerativeAccentProbabilityAttachment;
    std::unique_ptr<SliderAttachment> seqGenerativeSlideProbabilityAttachment;
    std::unique_ptr<SliderAttachment> seqGenerativeTieProbabilityAttachment;
    std::unique_ptr<SliderAttachment> numberOfTonesAttachment;
    std::unique_ptr<SliderAttachment> lowerNoteAttachment;
    std::unique_ptr<SliderAttachment> rangeNoteAttachment;
    std::unique_ptr<SliderAttachment> seqLengthAttachment;
    std::unique_ptr<SliderAttachment> lfoWaveformAttachment;
    std::unique_ptr<SliderAttachment> lfoRateAttachment;
    std::unique_ptr<SliderAttachment> lfoDepthAttachment;
    std::unique_ptr<SliderAttachment> lfoDestinationAttachment;
    // shared LCD menu page component (pages: PST, OVD, MOD, SEQ)
    std::unique_ptr<MenuPage> menuPage;
    SeqKeyboard* seqKeyboard;

    // our value tree state
    juce::AudioProcessorValueTreeState& valueTreeState;

    KnobLookAndFeel knobLookAndFeel;
    ModKnobLookAndFeel modKnobLookAndFeel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JC303Editor)
};
