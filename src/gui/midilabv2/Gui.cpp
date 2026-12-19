#include "Gui.h"
#if JUCE_LINUX
 #include "../../MelodyImport.h"
#endif
#include "../../sequencer/PatternBank303.h"
#ifdef JC303_HEADPHONES
 #include <SDL2/SDL.h>
 #include <thread>
#endif

struct JC303Editor::Phones
{
   #ifdef JC303_HEADPHONES
    const juce::File config = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                  .getChildFile ("JC303.headphones");
    juce::String name = config.loadFileAsString();
    SDL_AudioDeviceID device = 0;
    std::atomic<bool> busy { false };
    bool opening = false;
    bool exclusive = false;
    juce::uint32 started = 0;
    bool ready = SDL_InitSubSystem (SDL_INIT_AUDIO) == 0;
    std::unique_ptr<JC303::HeadphoneFeed> feed;

    ~Phones()
    {
        if (device != 0) SDL_CloseAudioDevice (device);
        if (ready) SDL_QuitSubSystem (SDL_INIT_AUDIO);
    }

    static void render (void* data, Uint8* bytes, int length)
    {
        auto& stream = *static_cast<JC303::HeadphoneFeed*> (data);
        auto* out = reinterpret_cast<float*> (bytes);
        const int frames = length / static_cast<int> (2 * sizeof (float));
        const auto read = stream.fifo.read (frames);
        const auto* src = stream.samples.getReadPointer (0);
        for (int i = 0; i < frames; ++i)
        {
            const float sample = i < read.blockSize1 ? src[read.startIndex1 + i]
                : i < read.blockSize1 + read.blockSize2 ? src[read.startIndex2 + i - read.blockSize1] : 0.f;
            out[2*i] = out[2*i+1] = sample;
        }
    }
   #endif
};

#ifdef JC303_HEADPHONES
void JC303Editor::choosePhones()
{
    if (phones->busy || phones->opening || phones->device != 0) return;
    juce::PopupMenu menu;
    menu.addSectionHeader ("Headphone output");
    juce::StringArray names;
    for (int i = 0; i < SDL_GetNumAudioDevices (0); ++i)
        if (auto* name = SDL_GetAudioDeviceName (i, 0))
        {
            const auto label = juce::String::fromUTF8 (name);
            names.add (label);
            menu.addItem (names.size(), label, true, label == phones->name);
        }
    if (names.isEmpty()) menu.addItem (1, "No devices available", false);
    juce::Component::SafePointer<JC303Editor> editor (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&phonesMenu),
        [editor, names] (int id)
        {
            if (editor == nullptr || editor->phones->busy || editor->phones->opening ||
                id <= 0 || id > names.size()) return;
            auto& output = *editor->phones;
            output.name = names[id - 1];
            output.config.replaceWithText (output.name);
            editor->phonesButton.setTooltip ("Headphones: " + output.name);
            if (editor->previewPhones.getToggleState()) editor->togglePhones (true);
        });
}

void JC303Editor::togglePhones (bool previewChange)
{
    if (phones->busy || phones->opening) return;
    const bool exclusive = previewChange ? phonesButton.getToggleState() : ! phonesButton.getToggleState();
    const bool preview = previewPhones.getToggleState();
    phones->exclusive = exclusive;
    if (phones->device != 0)
    {
        if (exclusive || preview)
        {
            processorRef.routeHeadphones (phones->feed.get(), exclusive);
            phonesButton.setToggleState (exclusive, juce::dontSendNotification);
            melodyStatus.setText (exclusive ? "Headphones only" : "Preview ready", juce::dontSendNotification);
            return;
        }
        processorRef.routeHeadphones (nullptr);
        phonesButton.setToggleState (false, juce::dontSendNotification);
        melodyStatus.setText ("Main output", juce::dontSendNotification);
        closePhones();
        return;
    }
    if (! exclusive && ! preview) return;
    if (phones->name.isEmpty()) return choosePhones();
    const auto rate = processorRef.getSampleRate();
    if (rate <= 0 || !phones->ready) return;
    const auto block = juce::jmax (512, processorRef.getBlockSize());
    phones->feed = std::make_unique<JC303::HeadphoneFeed> (4 * block + 1, rate);
    phones->feed->samples.clear();
    phones->feed->fifo.finishedWrite (block);
    phones->started = juce::Time::getMillisecondCounter();
    phones->opening = true;
    previewPhones.setEnabled (false);
    phones->busy = true;
    phonesButton.setEnabled (false);
    phonesMenu.setEnabled (false);
    melodyStatus.setText ("Opening phones...", juce::dontSendNotification);
    std::thread ([output = phones, rate]
    {
        SDL_AudioSpec spec {};
        spec.freq = juce::roundToInt (rate);
        spec.format = AUDIO_F32SYS;
        spec.channels = 2;
        spec.samples = 512;
        spec.callback = Phones::render;
        spec.userdata = output->feed.get();
        output->device = SDL_OpenAudioDevice (output->name.toRawUTF8(), 0, &spec, nullptr, 0);
        if (output->device != 0) SDL_PauseAudioDevice (output->device, 0);
        output->busy = false;
    }).detach();
}

void JC303Editor::closePhones()
{
    previewPhones.setEnabled (false);
    phones->busy = true;
    phonesButton.setEnabled (false);
    std::thread ([output = phones]
    {
        SDL_CloseAudioDevice (output->device);
        output->device = 0;
        output->busy = false;
    }).detach();
}

void JC303Editor::updatePhones()
{
    if (!phones) return;
    const bool late = juce::Time::getMillisecondCounter() - phones->started >= 3000;
    if (phones->busy)
    {
        if (phones->opening && late)
            melodyStatus.setText ("Phones timeout", juce::dontSendNotification);
        return;
    }
    if (phones->opening)
    {
        phones->opening = false;
        if (phones->device == 0 || late || phones->feed->sampleRate != processorRef.getSampleRate() ||
            SDL_GetAudioDeviceStatus (phones->device) != SDL_AUDIO_PLAYING)
        {
            melodyStatus.setText (late ? "Phones timeout" : "Phones unavailable", juce::dontSendNotification);
            if (phones->device != 0) return closePhones();
        }
        else
        {
            processorRef.routeHeadphones (phones->feed.get(), phones->exclusive);
            phonesButton.setToggleState (phones->exclusive, juce::dontSendNotification);
            melodyStatus.setText (phones->exclusive ? "Headphones only" : "Preview ready", juce::dontSendNotification);
        }
    }
    phonesButton.setEnabled (true);
    previewPhones.setEnabled (true);
    phonesMenu.setEnabled (phones->device == 0);
    if (phones->device == 0)
        phones->feed.reset();
    else if (phones->feed->sampleRate != processorRef.getSampleRate()
             || SDL_GetAudioDeviceStatus (phones->device) == SDL_AUDIO_STOPPED)
        melodyStatus.setText ("Reconnect phones", juce::dontSendNotification);
}
#endif

namespace
{
constexpr auto& computerNoteKeys = SeqNoteKeys::keys;
}

//==============================================================================
JC303Editor::JC303Editor (JC303& p, juce::AudioProcessorValueTreeState& vts)
    : AudioProcessorEditor (&p), processorRef (p), valueTreeState (vts)
{
    // Create and configure rotary sliders for each parameter
    addAndMakeVisible(waveformSlider = createKnob("medium", false, "WAVEFORM"));
    addAndMakeVisible(volumeSlider = createKnob("medium", false, "VOLUME",
        [] (juce::Slider& knob, bool) {
            knob.setValue(knob.getValue() == knob.getMaximum() ? knob.getMinimum() : knob.getMaximum(),
                          juce::sendNotificationSync);
        }));
    addAndMakeVisible(tuningSlider = createKnob("medium", false, "TUNING",
        [this] (juce::Slider& knob, bool shift) {
            if (shift) showTuningMenu();
            else knob.setValue(0.0, juce::sendNotificationSync);
        }));
    tuningSlider->setTooltip("Right-click: centre tuning. Shift + right-click: tuning menu.");
    volumeSlider->setTooltip("Right-click: full volume, or mute if already at 100%.");
    addAndMakeVisible(tuningScaleLabel = new juce::Label());
    tuningScaleLabel->setFont(juce::Font(11.0f));
    tuningScaleLabel->setColour(juce::Label::textColourId, juce::Colour(28, 28, 28).withAlpha(0.75f));
    tuningScaleLabel->setJustificationType(juce::Justification::centred);
    tuningScaleLabel->setMinimumHorizontalScale(0.7f);
    tuningScaleLabel->setInterceptsMouseClicks(false, false);
    addAndMakeVisible(cutoffFreqSlider = createKnob("medium", false, "CUTOFF FREQ"));
    addAndMakeVisible(resonanceSlider = createKnob("medium", false, "RESONANCE"));
    addAndMakeVisible(envelopModSlider = createKnob("medium", false, "ENVMOD"));
    addAndMakeVisible(decaySlider = createKnob("medium", false, "DECAY"));
    addAndMakeVisible(accentSlider = createKnob("medium", false, "ACCENT"));
    // MODs row
    addAndMakeVisible(normalDecaySlider = createKnob("small"));
    addAndMakeVisible(accentDecaySlider = createKnob("small"));
    addAndMakeVisible(feedbackFilterSlider = createKnob("small"));
    addAndMakeVisible(softAttackSlider = createKnob("small"));
    addAndMakeVisible(slideTimeSlider = createKnob("small"));
    addAndMakeVisible(sqrDriverSlider = createKnob("small"));
    // on/off mod switch
    addAndMakeVisible(switchModButton = createSwitch());
    //addAndMakeVisible(ledModButton = createLed("switchModState"));
    // overdrive
    addAndMakeVisible(overdriveLevelSlider = createKnob("medium", false, "DRIVE"));
    addAndMakeVisible(overdriveDryWetSlider = createKnob("medium", false, "DRY/WET"));
    // on/off overdrive switch
    addAndMakeVisible(switchOverdriveButton = createSwitch());
    //addAndMakeVisible(ledOverdriveButton = createLed("switchOverdriveState"));
    // overdrive model select component
    menuPage = std::make_unique<MenuPage>(valueTreeState, MenuPage::buildPages(processorRef.getModelListNames()), &processorRef.getStateLock());
    addAndMakeVisible(*menuPage);
    addAndMakeVisible(seqKeyboard = new SeqKeyboard(48));

    // generative sequencer controls
    addAndMakeVisible(seqPlayButton = createSwitchStepSeq(SwitchStepSeqButton::Mode::Toggle, SwitchStepSeqButton::Size::Large));
    addAndMakeVisible(seqClearButton = createSwitchStepSeq(SwitchStepSeqButton::Mode::Press, SwitchStepSeqButton::Size::Small));
    addAndMakeVisible(seqRecButton = createSwitchStepSeq(SwitchStepSeqButton::Mode::Toggle, SwitchStepSeqButton::Size::Small));
    addAndMakeVisible(seqRestButton = createSwitchStepSeq(SwitchStepSeqButton::Mode::Press, SwitchStepSeqButton::Size::Small));
    addAndMakeVisible(seqPlayButtonLabel = createSeqButtonLabel("PLAY/STOP"));
    addAndMakeVisible(seqClearButtonLabel = createSeqButtonLabel("CLEAR"));
    addAndMakeVisible(seqRecButtonLabel = createSeqButtonLabel("REC"));
    addAndMakeVisible(seqRestButtonLabel = createSeqButtonLabel("REST"));
    addAndMakeVisible(seqGenerateButton = createSwitchStepSeq(SwitchStepSeqButton::Mode::Press, SwitchStepSeqButton::Size::Small));
    addAndMakeVisible(seqGenerateButtonLabel = new juce::Label());
    seqGenerateButtonLabel->setText("gen", juce::dontSendNotification);
    seqGenerateButtonLabel->setJustificationType(juce::Justification::centredRight);
    seqGenerateButtonLabel->setFont(juce::Font(12.0f));
    seqGenerateButtonLabel->setMinimumHorizontalScale(0.5f);
    seqGenerateButtonLabel->setColour(juce::Label::textColourId, juce::Colours::black);
    seqGenerateButtonLabel->setColour(juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    seqGenerateButtonLabel->setEditable(false);
    seqGenerateButtonLabel->setInterceptsMouseClicks(false, false);
    addAndMakeVisible(seqGenerativeFillSlider = createModKnob("FILL"));
    addAndMakeVisible(seqGenerativeAccentProbabilitySlider = createModKnob("ACC"));
    addAndMakeVisible(seqGenerativeSlideProbabilitySlider = createModKnob("SLIDE"));
    addAndMakeVisible(seqGenerativeTieProbabilitySlider = createModKnob("TIE"));
    addAndMakeVisible(numberOfTonesSlider = createModKnob("TONES"));
    addAndMakeVisible(lowerNoteSlider = createModKnob("LOW"));
    addAndMakeVisible(rangeNoteSlider = createModKnob("RANGE"));
    // sequencer controls
    addAndMakeVisible(seqLengthSlider = createModKnob("LEN"));
    // LFO controls
    addAndMakeVisible(lfoRateSlider = createModKnob("RATE"));
    addAndMakeVisible(lfoDepthSlider = createModKnob("DEPTH"));
    addAndMakeVisible(lfoDestinationSlider = createModKnob("DEST"));
    addAndMakeVisible(lfoWaveformSlider = createModKnob("WAVE"));

    // menu navigation controls
    addAndMakeVisible(menuPresetButton = createMenuSwitch(SequencerStepSelector::Mode::Toggle, "PST"));
    addAndMakeVisible(menuOverdriveButton = createMenuSwitch(SequencerStepSelector::Mode::Toggle, "OVD"));
    addAndMakeVisible(menuModButton = createMenuSwitch(SequencerStepSelector::Mode::Toggle, "MOD"));
    addAndMakeVisible(menuSeqButton = createMenuSwitch(SequencerStepSelector::Mode::Toggle, "SEQ"));
    addAndMakeVisible(menuPrevButton = createMenuSwitch(SequencerStepSelector::Mode::Press, "<<"));
    addAndMakeVisible(menuNextButton = createMenuSwitch(SequencerStepSelector::Mode::Press, ">>"));
    addAndMakeVisible(menuDecButton = createMenuSwitch(SequencerStepSelector::Mode::Press, "-"));
    addAndMakeVisible(menuIncButton = createMenuSwitch(SequencerStepSelector::Mode::Press, "+"));
    addAndMakeVisible(menuKnob = createKnob("medium"));
    menuKnob->setRange(0.0, 100.0);

    // assignable macro knobs (shift-click -> assign current MOD item)
    addAndMakeVisible(modAssign1 = createAssignableSlider("Filter morph", modAssign1Label));
    addAndMakeVisible(modAssign2 = createAssignableSlider("Filter fm", modAssign2Label));
    menuPage->bindAssignableSlider(0, modAssign1, modAssign1Label);
    menuPage->bindAssignableSlider(1, modAssign2, modAssign2Label);
    menuPage->syncAssignablesFromState();   // saved with the state; presets assign them too

    menuPresetButton->onClick = [this] { selectMenu(0); };
    menuOverdriveButton->onClick = [this] { selectMenu(1); };
    menuModButton->onClick = [this] { selectMenu(2); };
    menuSeqButton->onClick = [this] { selectMenu(3); };
    menuPrevButton->onPress = [this] { menuPage->indexStep(-1); };
    menuNextButton->onPress = [this] { menuPage->indexStep(1); };
    menuDecButton->onPress = [this] { menuPage->valueStep(-1); };
    menuIncButton->onPress = [this] { menuPage->valueStep(1); };
    menuKnob->onValueChange = [this] { menuPage->setValue((float) menuKnob->getValue()); };
    {
        // Capture with a SafePointer: the MenuPage APVTS listener (registered on
        // the audio processor) can outlive the editor, so a bare `this` capture
        // would deref a freed editor when the host tears down and recreates the
        // window and a stale parameter callback fires later.
        const auto editorSaver = juce::Component::SafePointer<JC303Editor>(this);
        menuPage->onCurrentItemChanged = [editorSaver] (float v)
        {
            auto* editor = editorSaver.getComponent();
            if (editor == nullptr || editor->menuPage == nullptr)
                return;
            const bool editable = (v >= 0.0f);
            const bool stepable = editable || editor->menuPage->currentItemIsAction();
            if (editor->menuKnob != nullptr)      editor->menuKnob->setEnabled(editable);
            if (editor->menuDecButton != nullptr) editor->menuDecButton->setEnabled(stepable);
            if (editor->menuIncButton != nullptr) editor->menuIncButton->setEnabled(stepable);
            if (editable && editor->menuKnob != nullptr)
                editor->menuKnob->setValue(v, juce::dontSendNotification);
        };
    }

    // Presets > Preset: - / + load the previous / next factory preset (wrapping), the list picks any
    menuPage->setAction("preset", {
        [this] (float direction)
        {
            const int n = processorRef.getNumPrograms();
            if (n == 0)
                return;   // the current bank has no presets yet
            processorRef.setCurrentProgram((processorRef.getCurrentProgram() + (direction < 0 ? n - 1 : 1)) % n);
        },
        [this] { return processorRef.getProgramName(processorRef.getCurrentProgram()); },
        [this] (int index)
        {
            if (index >= 0 && index < processorRef.getNumPrograms() && index != processorRef.getCurrentProgram())
                processorRef.setCurrentProgram(index);
        } });

    // Presets > Bank: - / + switch the preset bank (factory, or any folder the user created in the presets
    // folder), the list picks any. Switching clears the loaded presets and loads the new bank's first preset.
    menuPage->setAction("bank", {
        [this] (float direction)
        {
            const auto banks = presetBanks();
            if (banks.size() < 2)
                return;   // only the default factory bank exists
            const int cur = juce::jmax(0, banks.indexOf(currentPresetBank()));
            loadPresetBank(banks[(cur + (direction < 0 ? (int) banks.size() - 1 : 1)) % (int) banks.size()]);
            processorRef.setCurrentProgram(0);   // the new bank's first preset becomes the default
            menuPage->refreshPresetOptions();
        },
        [this] { return currentPresetBank(); },
        [this] (int index)
        {
            const auto banks = presetBanks();
            if (index < 0 || index >= banks.size())
                return;
            loadPresetBank(banks[(size_t) index]);
            processorRef.setCurrentProgram(0);
            menuPage->refreshPresetOptions();
        } });

    // Sequencer > Undo: - undoes, + redoes the last gen / re-roll / clear
    menuPage->setAction("seqUndo", {
        [this] (float direction)
        {
            processorRef.seqCommand(direction < 0 ? JC303::SeqCommand::Undo : JC303::SeqCommand::Redo);
        },
        [this]
        {
            auto& seq = processorRef.getSequencer();
            return "-" + juce::String(seq.undoCount()) + " +" + juce::String(seq.redoCount());
        } });

    // Presets > Save / New / Rename / Delete: the MenuPage drives the interaction, these hooks do
    // the file work so the memory always mirrors the bank's folder (each op reloads from disk).
    menuPage->onSave = [this] { return processorRef.saveCurrentPreset(); };
    menuPage->onCreatePreset = [this] (const juce::String& name) { return processorRef.createNewPreset (name); };
    menuPage->onRenamePreset = [this] (const juce::String& name) { return processorRef.renameCurrentPreset (name); };
    menuPage->onDeletePreset = [this] { return processorRef.deleteCurrentPreset(); };

    selectMenu(0);   // default menu page: the Presets page; after the callback is set so the knob syncs

    for (int slot = 0; slot < PatternText303::rowCount; ++slot)
    {
        auto& button = patternSlots[slot];
        button.setButtonText (juce::String (slot + 1));
        button.setTooltip ("Click to edit. Hold right mouse button to play this pattern in sync.");
        button.onHold = [this, slot] (bool held)
        {
            auto& seq = processorRef.getSequencer();
            if (! held)
            {
                processorRef.previewPattern (-1);
                seq.holdPattern (-1);
            }
            else if (seq.isRunning())
            {
                if (previewPhones.getToggleState()) processorRef.previewPattern (slot);
                else seq.holdPattern (slot);
            }
        };
        button.setWantsKeyboardFocus (false);
        addAndMakeVisible (button);
        button.onClick = [this, slot]
        {
            if (processorRef.getSequencer().isRunning())
                followSlot.setToggleState (false, juce::dontSendNotification);
            showPatternSlot (slot);
        };
    }
    followSlot.setToggleState (true, juce::dontSendNotification);
    followSlot.setWantsKeyboardFocus (false);
    addAndMakeVisible (followSlot);
    const auto setupTranspose = [this] (ModifierButton& button, int direction)
    {
        button.setWantsKeyboardFocus (false);
        button.setTriggeredOnMouseDown (true);
        button.setTooltip ("Transpose displayed pattern: click = semitone, right-click = octave. Shift = all patterns.");
        button.onPress = [this, direction] (juce::ModifierKeys mods)
        {
            const int delta = direction * (mods.isRightButtonDown() ? 12 : 1);
            if (processorRef.getSequencer().transposePatternSlot (visibleSlot, delta, mods.isShiftDown()))
                processorRef.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
        };
        addAndMakeVisible (button);
    };
    setupTranspose (transposeUp, 1);
    setupTranspose (transposeDown, -1);
    loopLabel.setText ("LoopLen", juce::dontSendNotification);
    loopLabel.setColour (juce::Label::textColourId, juce::Colours::black);
    addAndMakeVisible (loopLabel);
    loopLength.setSliderStyle (juce::Slider::IncDecButtons);
    loopLength.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 34, 20);
    loopLength.setRange (1, PatternText303::rowCount, 1);
    loopLength.setTooltip ("Number of stored 16-step patterns to play starting at slot 1");
    loopLength.onValueChange = [this]
    {
        if (auto* param = valueTreeState.getParameter ("seqLength"))
        {
            const auto steps = static_cast<float> (loopLength.getValue() * PatternText303::stepsPerRow);
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 (steps));
            param->endChangeGesture();
        }
    };
    addAndMakeVisible (loopLength);
    const auto highlightActive = [] (juce::TextButton& button)
    {
        button.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff60efac));
        button.setColour (juce::TextButton::textColourOnId, juce::Colour (0xff081b16));
    };
    highlightActive (numberedSync);
    highlightActive (phonesButton);
    numberedSync.setClickingTogglesState (true);
    numberedSync.setWantsKeyboardFocus (false);
    numberedSync.setTooltip ("Follow Mixxx's numbered MIDI beats. "
                             "Waits for the beat marker, then joins on the next beat.");
    numberedSync.onClick = [this]
    {
        processorRef.getSequencer().setNumberedSync (numberedSync.getToggleState());
    };
    addAndMakeVisible (numberedSync);
    quickClock.setWantsKeyboardFocus (false);
    quickClock.setTooltip ("Switch between MIDI and the internal clock. Internal gives local Play/Stop.");
    quickClock.onClick = [this]
    {
        processorRef.setQuickClockInternal (processorRef.getSequencer().getSyncMode()
                                            != AcidSequencer303::SyncMode::Internal);
    };
    if (processorRef.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
    {
        addAndMakeVisible (quickClock);
       #ifdef JC303_HEADPHONES
        phones = std::make_shared<Phones>();
        previewPhones.setWantsKeyboardFocus (false);
        previewPhones.onClick = [this] { togglePhones (true); };
        addAndMakeVisible (previewPhones);
        phonesButton.setWantsKeyboardFocus (false);
        phonesMenu.setWantsKeyboardFocus (false);
        phonesButton.setTooltip ("Headphones: " + phones->name);
        phonesMenu.setTooltip ("Choose headphone output");
        phonesButton.onClick = [this] { togglePhones(); };
        phonesMenu.onClick = [this] { choosePhones(); };
        addAndMakeVisible (phonesButton);
        addAndMakeVisible (phonesMenu);
       #endif
        patternMenu.setWantsKeyboardFocus (false);
        patternMenu.onClick = [this]
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Import patterns 1-8...");
            menu.addItem (2, "Export patterns 1-8...");
            const juce::Component::SafePointer<JC303Editor> editor (this);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&patternMenu),
                    [editor] (int choice)
                    {
                        if (editor != nullptr && choice != 0) editor->choosePatterns (choice == 2);
                    });
        };
       #if JUCE_LINUX
        importHeight = 68;
        mixxxPart.addItem ("Melody", 1);
        mixxxPart.addItem ("Bass", 2);
        mixxxPart.addItem ("High", 3);
        mixxxPart.setSelectedId (1, juce::dontSendNotification);
        mixxxPart.setTooltip ("D1-D4: select the Mixxx part to import.");
        importGlide.setTooltip ("Mixxx and Furnace: slide between consecutive identical pitches.");
        importAccent.setTooltip ("Accent note attacks about 3 dB above the imported median level.");
        importNext.setToggleState (true, juce::dontSendNotification);
        importNext.setTooltip ("Copy from the next MIDI 1, or next LoopLen boundary without numbered MIDI. Off: last completed bars.");
        for (auto* toggle : { &importNext, &importGlide, &importAccent })
        {
            toggle->setWantsKeyboardFocus (false);
            addAndMakeVisible (toggle);
        }
        addAndMakeVisible (mixxxPart);
        for (int i = 0; i < 4; ++i)
        {
            auto& button = fromMixxx[i];
            highlightActive (button);
            button.setButtonText ("D" + juce::String (i + 1));
            button.setTooltip ("Copy bars from Mixxx deck " + juce::String (i + 1)
                               + " on step 1. Right-click to lock/unlock repeated imports.");
            button.onPress = [this, i] (juce::ModifierKeys mods) { chooseImport (i + 1, mods.isRightButtonDown()); };
            button.setWantsKeyboardFocus (false);
            addAndMakeVisible (button);
        }
        highlightActive (fromFurnace);
        fromFurnace.setTooltip ("Merge checked channels on step 1. Right-click to lock/unlock repeated imports.");
        fromFurnace.setWantsKeyboardFocus (false);
        fromFurnace.onPress = [this] (juce::ModifierKeys mods) { chooseImport (0, mods.isRightButtonDown()); };
        allChannels.setWantsKeyboardFocus (false);
        allChannels.setTooltip ("Select or clear all Furnace channels");
        allChannels.onClick = [this]
        {
            for (auto* channel : channels)
                channel->setToggleState (allChannels.getToggleState(), juce::dontSendNotification);
        };
        addAndMakeVisible (allChannels);
        channelView.setViewedComponent (&channelStrip, false);
        channelView.setScrollBarsShown (false, true);
        channelView.setScrollBarThickness (9);
        addAndMakeVisible (channelView);
        addAndMakeVisible (fromFurnace);
        addAndMakeVisible (melodyStatus);
        setChannelCount (4);
       #endif
    }

    // sequencer step toggles (note/rest editing) and click-to-select display LEDs
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        addAndMakeVisible(seqStepButtons[i] = createSwitch());
        addAndMakeVisible(stepSelectors[i] = new SequencerStepSelector());
    }

    // pitch name (C2, F#6, ...) overlaid on each step button, in the display's pixel font
    {
        juce::Font noteFont(juce::Typeface::createSystemTypefaceFor(BinaryData::PressStart2PRegular_ttf,
                                                                    BinaryData::PressStart2PRegular_ttfSize));
        noteFont.setHeight(9.0f);
        for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        {
            auto* lbl = new StepNoteLabel();
            seqStepNoteLabels[i] = lbl;
            addAndMakeVisible(lbl);
            lbl->setFont(noteFont);
            lbl->setJustificationType(juce::Justification::centred);
            lbl->setMinimumHorizontalScale(0.7f);
            lbl->setColour(juce::Label::backgroundColourId, juce::Colours::transparentBlack);
            lbl->setInterceptsMouseClicks(false, false);
        }
    }

    // per-step accent and slide/tie micro toggles (small sequencer-button art),
    // one stacked column below each note button, in that order (top to bottom)
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        addAndMakeVisible(seqAccentButtons[i] = new SequencerStepSelector());
        addAndMakeVisible(seqSlideButtons[i] = new SequencerStepSelector());
    }

    // wire step toggles to sequencer note state (write-through on user toggle)
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        const int step = i;
        using Field = AcidSequencer303::StepField;
        const auto copyField = [this, step] (Field field)
        {
            processorRef.getSequencer().copyStepFieldToAllPatterns (step, field);
            processorRef.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
        };
        seqStepButtons[i]->onRightClick = [copyField] { copyField (Field::Note); };
        stepSelectors[i]->onRightClick = seqStepButtons[i]->onRightClick;
        seqAccentButtons[i]->onRightClick = [copyField] { copyField (Field::Accent); };
        seqSlideButtons[i]->onRightClick = [copyField] { copyField (Field::Slide); };
        seqStepButtons[i]->onClick = [this, step]
        {
            auto& seq = processorRef.getSequencer();
            const bool on = seqStepButtons[step]->getToggleState();
            seq.setRest(step, !on);
            if (! on)
                seq.setReverse(step, false);   // a rest has no reverse state
            else
                selectStepFromSelector (step);
        };
        // shift-click toggles the step's reverse flag (turning the note on if it was a rest)
        seqStepButtons[i]->onShiftClick = [this, step]
        {
            auto& seq = processorRef.getSequencer();
            if (seq.stepOn(step))
            {
                seq.setReverse(step, ! seq.reverseOn(step));
            }
            else
            {
                seq.setRest(step, false);
                seq.setReverse(step, true);
                selectStepFromSelector (step);
            }
        };
        // micro toggles write their flag directly (button ON == feature active)
        seqAccentButtons[i]->setClickTogglesState(true);
        seqSlideButtons[i]->setClickTogglesState(true);
        // shift-click sets the secondary state: mute on the accent toggle, hammer on the slide toggle
        seqAccentButtons[i]->setSecondaryEnabled(true);
        seqSlideButtons[i]->setSecondaryEnabled(true);
        seqAccentButtons[i]->onClick = [this, step]
        {
            const int state = seqAccentButtons[step]->getState();
            processorRef.getSequencer().setAccent(step, state == 1);
            processorRef.getSequencer().setStepMute(step, state == SequencerStepSelector::kSecondary);
        };
        // shared slide/tie toggle, as in aciduino: slide (or hammer) on a note, tie on a rest
        // (labelled "slide": on the TB-303 both are the same hold-into-next-step flag)
        seqSlideButtons[i]->onClick = [this, step]
        {
            auto& seq = processorRef.getSequencer();
            const int state = seqSlideButtons[step]->getState();
            if (seq.stepOn(step))
            {
                seq.setSlide(step, state == 1);
                seq.setHammer(step, state == SequencerStepSelector::kSecondary);
            }
            else
                seq.setTie(step, state != 0);
        };
        // clicking an LED selects the step to edit
        stepSelectors[i]->onClick = [this, step] { selectStepFromSelector(step); };
    }

    // rec on/off + rest entry (rec cursor also drives the keyboard in rec mode)
    seqRecButton->setTooltip ("Record step by step\nComputer keys: Y X C V B N = C D E F G A");
    seqRecButton->onClick = [this]
    {
        auto& seq = processorRef.getSequencer();
        seq.setRecState(seqRecButton->getToggleState());
        if (seq.isRecOn())
            seq.setRecStep(static_cast<uint8_t>(selectedStep));
    };
    // gen: new pattern; Shift: new pitches, same rhythm; Alt: new rhythm, same pitches
    seqGenerateButton->setTooltip("gen: new pattern\nShift: new pitches, same rhythm\nAlt: new rhythm, same pitches");
    seqGenerateButton->onPress = [this]
    {
        const auto mods = juce::ModifierKeys::currentModifiers;
        processorRef.seqCommand(mods.isShiftDown() ? JC303::SeqCommand::GeneratePitches
                                : mods.isAltDown() ? JC303::SeqCommand::GenerateRhythm
                                                   : JC303::SeqCommand::Generate);
    };
    seqClearButton->setTooltip ("Clear the displayed pattern. Right-click to clear all patterns.");
    seqClearButton->onPress = [this] { processorRef.requestClearPatternSlot (visibleSlot); };
    seqClearButton->onRightPress = [this] { processorRef.seqCommand (JC303::SeqCommand::Clear); };
    // Play/Stop goes straight to the sequencer command channel instead of the
    // seqPlayState param latch: the sequencer may be started/stopped by the host
    // transport, MIDI clock or note-trigger, which leaves the param value stale
    // and makes a later click a no-op.  The timer keeps the LED synced to
    // seq.isRunning(), so every click here always emits a fresh command.
    seqPlayButton->setTooltip("Play / Stop\nHost or MIDI Clock sync follows the external transport.");
    seqPlayButton->onClick = [this]
    {
        // External sync cannot start until its clock is running.
        if (! processorRef.requestSequencerPlayback (seqPlayButton->getToggleState()))
            seqPlayButton->setToggleState (false, juce::dontSendNotification);
    };
    // shift-click: start playing in reverse, or flip the direction while running
    seqPlayButton->onShiftClick = [this]
    {
        auto& seq = processorRef.getSequencer();
        if (seq.isRunning())
        {
            seq.setReversePlayback(! seq.getReversePlayback());
        }
        else if (seq.getSyncMode() == AcidSequencer303::SyncMode::Internal || seq.getClockAlive())
        {
            seq.setReversePlayback(true);
            processorRef.seqCommand(JC303::SeqCommand::Play);
        }
    };
    seqRestButton->onPress = [this]
    {
        auto& seq = processorRef.getSequencer();
        if (seq.isRecOn())
        {
            seq.recRest();
        }
        else
        {
            seq.setRest(selectedStep, true);
            const int steps = PatternText303::stepsPerRow;
            selectedStep = (selectedStep / steps) * steps + (selectedStep + 1) % steps;
            updateKeyboardForSelectedStep();
        }
    };

    // keyboard edits the note of the selected step (monophonic); in rec mode
    // every key press records at the rec cursor and advances to the next step
    seqKeyboard->getKeyboardComponent().clearKeyMappings();
    seqKeyboard->onNoteOn = [this] (int midiNote, float velocity)
    {
        juce::ignoreUnused (velocity);
        auto& seq = processorRef.getSequencer();
        if (seq.isRecOn())
        {
            seq.recNoteKeepFlags(static_cast<uint8_t>(midiNote));
            selectedStep = seq.getRecStep();
            updateKeyboardForSelectedStep();
        }
        else
        {
            seq.setStepData(selectedStep, static_cast<uint8_t>(midiNote));
        }
    };

    // mouse-wheel over the keyboard transposes the selected step's note by
    // octaves; in rec mode the selected step is the rec cursor
    seqKeyboard->onOctaveScroll = [this] (int deltaSemitones)
    {
        auto& seq = processorRef.getSequencer();
        // Transpose can leave a note below the C0 floor; don't jump it back up
        const int note = seq.getRawNote (selectedStep);
        const int floor = std::min (static_cast<int> (SEQ303_NOTE_MIN), note);
        seq.setStepData (selectedStep, static_cast<uint8_t> (juce::jlimit (floor, 127, note + deltaSemitones)));
        updateKeyboardForSelectedStep();
    };

    seqKeyboard->onCycleOctave = [this] (int direction)
    {
        auto& seq = processorRef.getSequencer();
        const int next = SeqNoteKeys::cycle (seq.getRawNote (selectedStep), direction);
        seq.setStepData (selectedStep, static_cast<uint8_t> (next));
        seqKeyboard->setStartNote (next / 12 * 12);
        grabKeyboardFocus();
        updateKeyboardForSelectedStep();
    };

    // attach controls to processor parameters tree
    waveformAttachment.reset (new SliderAttachment (valueTreeState, "waveform", *waveformSlider));
    tuningAttachment.reset (new SliderAttachment (valueTreeState, "tuning", *tuningSlider));
    cutoffFreqAttachment.reset (new SliderAttachment (valueTreeState, "cutoff", *cutoffFreqSlider));
    resonanceAttachment.reset (new SliderAttachment (valueTreeState, "resonance", *resonanceSlider));
    envelopModAttachment.reset (new SliderAttachment (valueTreeState, "envmod", *envelopModSlider));
    decayAttachment.reset (new SliderAttachment (valueTreeState, "decay", *decaySlider));
    accentAttachment.reset (new SliderAttachment (valueTreeState, "accent", *accentSlider));
    volumeAttachment.reset (new SliderAttachment (valueTreeState, "volume", *volumeSlider));
    // MODs row
    normalDecayAttachment.reset(new SliderAttachment(valueTreeState, "normalDecay", *normalDecaySlider));
    accentDecayAttachment.reset(new SliderAttachment(valueTreeState, "accentDecay", *accentDecaySlider));
    feedbackFilterAttachment.reset(new SliderAttachment(valueTreeState, "feedbackFilter", *feedbackFilterSlider));
    softAttackAttachment.reset(new SliderAttachment(valueTreeState, "softAttack", *softAttackSlider));
    slideTimeAttachment.reset(new SliderAttachment(valueTreeState, "slideTime", *slideTimeSlider));
    sqrDriverAttachment.reset(new SliderAttachment(valueTreeState, "sqrDriver", *sqrDriverSlider));
    switchModButtonAttachment.reset(new ButtonAttachment(valueTreeState, "switchModState", *switchModButton));
    // overdrive
    overdriveLevelAttachment.reset(new SliderAttachment(valueTreeState, "overdriveLevel", *overdriveLevelSlider));
    overdriveDryWetAttachment.reset(new SliderAttachment(valueTreeState, "overdriveDryWet", *overdriveDryWetSlider));
    switchOverdriveButtonAttachment.reset(new ButtonAttachment(valueTreeState, "switchOverdriveState", *switchOverdriveButton));

    // generative sequencer attachments
    seqGenerativeFillAttachment.reset(new SliderAttachment(valueTreeState, "seqGenerativeFill", *seqGenerativeFillSlider));
    seqGenerativeAccentProbabilityAttachment.reset(new SliderAttachment(valueTreeState, "seqGenerativeAccentProbability", *seqGenerativeAccentProbabilitySlider));
    seqGenerativeSlideProbabilityAttachment.reset(new SliderAttachment(valueTreeState, "seqGenerativeSlideProbability", *seqGenerativeSlideProbabilitySlider));
    seqGenerativeTieProbabilityAttachment.reset(new SliderAttachment(valueTreeState, "seqGenerativeTieProbability", *seqGenerativeTieProbabilitySlider));
    numberOfTonesAttachment.reset(new SliderAttachment(valueTreeState, "numberOfTones", *numberOfTonesSlider));
    lowerNoteAttachment.reset(new SliderAttachment(valueTreeState, "lowerNote", *lowerNoteSlider));
    rangeNoteAttachment.reset(new SliderAttachment(valueTreeState, "rangeNote", *rangeNoteSlider));
    seqLengthAttachment.reset(new SliderAttachment(valueTreeState, "seqLength", *seqLengthSlider));
    lfoWaveformAttachment.reset(new SliderAttachment(valueTreeState, "lfoWaveform", *lfoWaveformSlider));
    lfoRateAttachment.reset(new SliderAttachment(valueTreeState, "lfoRate", *lfoRateSlider));
    lfoDepthAttachment.reset(new SliderAttachment(valueTreeState, "lfoDepth", *lfoDepthSlider));
    lfoDestinationAttachment.reset(new SliderAttachment(valueTreeState, "lfoDestination", *lfoDestinationSlider));

    setControlsLayout();

    // Make sure that before the constructor has finished, you've set the
    // editor's size to whatever you need it to be.
    setWantsKeyboardFocus(true);
    setSize (930, panelHeight + statusHeight + importHeight);
    showPatternSlot (0);
    startTimer(30);
}

JC303Editor::~JC303Editor()
{
    if (lockedSource >= 0) processorRef.getSequencer().cancelImport();
    processorRef.previewPattern (-1);
    processorRef.getSequencer().holdPattern (-1);
    stopTimer();
    if (phones) processorRef.routeHeadphones (nullptr);
    // Deleting the menu page is what unregisters its parameter listeners. Leaked, it kept
    // receiving parameter changes after the window closed, and its actions called into this
    // editor once it was freed: a segfault in process() at the next host parameter event.
    menuPage.reset();
}

#if JUCE_LINUX
namespace
{
struct ChannelToggle final : juce::ToggleButton
{
    using juce::ToggleButton::ToggleButton;

    void paintButton (juce::Graphics& g, bool hover, bool down) override
    {
        getLookAndFeel().drawTickBox (g, *this, 0, 4, 16, 16, getToggleState(), isEnabled(), hover, down);
        g.setColour (findColour (textColourId));
        g.setFont (13.0f);
        g.drawText (getButtonText(), getLocalBounds().withTrimmedLeft (16), juce::Justification::centredLeft);
    }
};
}

void JC303Editor::setChannelCount (int count)
{
    if (count < 1 || count > 128) return;
    if (count == channels.size()) return;
    const auto refreshAll = [this]
    {
        const bool selected = std::all_of (channels.begin(), channels.end(),
                [] (const auto* channel) { return channel->getToggleState(); });
        allChannels.setToggleState (selected, juce::dontSendNotification);
    };
    while (channels.size() > count) channels.removeLast();
    while (channels.size() < count)
    {
        const int i = channels.size();
        auto* button = channels.add (new ChannelToggle (juce::String (i + 1)));
        button->setWantsKeyboardFocus (false);
        button->setToggleState (i == 0, juce::dontSendNotification);
        button->onClick = refreshAll;
        channelStrip.addAndMakeVisible (*button);
    }
    refreshAll();
    int x = 0;
    for (auto* button : channels)
    {
        const int width = 20 + 8 * button->getButtonText().length();
        button->setBounds (x, 0, width, 24);
        x += width;
    }
    channelStrip.setSize (x, 24);
}

void JC303Editor::chooseImport (int source, bool right)
{
    auto& seq = processorRef.getSequencer();
    if (! right && waitingForOne && source == importSource && seq.applyImportNow())
    {
        waitingForOne = false;
        processorRef.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
        melodyStatus.setText (lockedSource >= 0 ? "Locked" : "Imported", juce::dontSendNotification);
        return;
    }
    ++melodyGeneration;
    readingMelody = waitingForOne = false;
    seq.cancelImport();
    if (right)
    {
        lockedSource = lockedSource == source ? -1 : source;
        lastWindow = seq.importWindow();
        for (int i = 0; i < 4; ++i)
        {
            fromMixxx[i].setToggleState (lockedSource == i + 1, juce::dontSendNotification);
            fromMixxx[i].setButtonText ("D" + juce::String (i + 1) + (lockedSource == i + 1 ? " LOCKED" : ""));
        }
        fromFurnace.setToggleState (lockedSource == 0, juce::dontSendNotification);
        fromFurnace.setButtonText (lockedSource == 0 ? "Copy Furnace LOCKED" : "Copy Furnace");
        if (lockedSource < 0)
        {
            melodyStatus.setText ("Unlocked", juce::dontSendNotification);
            return;
        }
    }
    fetchImport (source);
}

void JC303Editor::fetchImport (int source)
{
    importSource = source;
    if (source > 0) return requestMelody (true, juce::String (source));
    juce::StringArray selected;
    for (auto* channel : channels)
        if (channel->getToggleState()) selected.add (channel->getButtonText());
    if (selected.isEmpty())
        melodyStatus.setText ("Select a channel", juce::dontSendNotification);
    else
        requestMelody (false, selected.joinIntoString (","));
}

void JC303Editor::requestMelody (bool mixxx, juce::String source)
{
    const int slots = source == "0" ? 0
        : (processorRef.getSequencer().getTrackLength() + PatternText303::stepsPerRow - 1) / PatternText303::stepsPerRow;
    if (slots)
    {
        readingMelody = true;
        melodyStatus.setText ("Reading...", juce::dontSendNotification);
    }
    const juce::Component::SafePointer<JC303Editor> editor (this);
    const auto part = static_cast<MelodyImport::Part> (mixxxPart.getSelectedId());
    const bool glide = importGlide.getToggleState();
    const bool accent = mixxx && importAccent.getToggleState();
    const double ahead = mixxx && importNext.getToggleState() ? processorRef.beatsUntilOne() : -1;
    const int cycle = processorRef.getMidiInputLights().cycle;
    const auto generation = melodyGeneration;
    if (! juce::Thread::launch ([editor, mixxx, slots, source, part, glide, accent, ahead, cycle, generation]
    {
        const auto result = MelodyImport::read (mixxx, source, slots, part, glide, accent, ahead, cycle);
        juce::MessageManager::callAsync ([editor, slots, result, generation]
        {
            if (editor != nullptr && (! slots || editor->melodyGeneration == generation))
                editor->finishMelody (slots, result);
        });
    }))
        finishMelody (slots, "Unavailable");
}

void JC303Editor::finishMelody (int slots, const juce::String& result)
{
    if (slots == 0)
    {
        if (result.startsWith ("COUNT ")) setChannelCount (result.substring (6).getIntValue());
        return;
    }
    readingMelody = false;
    auto label = result.isEmpty() || result.startsWith ("OK ") ? juce::String ("Read failed") : result;
    if (slots > 0 && result.startsWith ("OK ") &&
        processorRef.getSequencer().loadTextRows (1, result.substring (3).toStdString(), slots, true))
    {
        waitingForOne = processorRef.getSequencer().importPending();
        if (! waitingForOne)
            processorRef.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
        label = waitingForOne ? "Queued for 1" : lockedSource >= 0 ? "Locked" : "Imported";
    }
    melodyStatus.setText (label, juce::dontSendNotification);
}
#endif

bool JC303Editor::keyPressed (const juce::KeyPress& key)
{
    // Preset row interactions (Save/New/Rename/Delete): Enter runs them, and while naming the
    // keyboard types the preset name.
    if (menuPage != nullptr && menuPage->handleKeyPress (key))
        return true;

    // Cmd/Ctrl+Z: undo the last gen / re-roll / clear; with Shift: redo
    if (key.getModifiers().isCommandDown()
        && juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) key.getKeyCode()) == 'Z')
    {
        processorRef.seqCommand (key.getModifiers().isShiftDown() ? JC303::SeqCommand::Redo
                                                                  : JC303::SeqCommand::Undo);
        return true;
    }

    const auto mods = key.getModifiers();
    if (! mods.isCtrlDown() && ! mods.isCommandDown() && ! mods.isAltDown())
    {
        const auto ch = key.getTextCharacter() ? key.getTextCharacter() : (juce::juce_wchar) key.getKeyCode();
        const int code = ch == 0xfc ? 0xdc : static_cast<int> (juce::CharacterFunctions::toUpperCase (ch));
        for (size_t i = 0; i < computerNoteKeys.size(); ++i)
        {
            if (code != computerNoteKeys[i])
                continue;
            if (! computerNoteHeld[i])
            {
                computerNoteHeld[i] = true;
                const int note = seqKeyboard->getStartNote() + SeqNoteKeys::offset (i);
                if (note <= 127)
                    seqKeyboard->onNoteOn (note, 0.75f);
            }
            return true;
        }
    }

    if (key.getKeyCode() != juce::KeyPress::spaceKey || mods.isCtrlDown()
        || mods.isCommandDown() || mods.isAltDown())
        return false;

    if (! mods.isShiftDown())
    {
        if (! spaceHeld)
        {
            spaceHeld = true;
            auto& seq = processorRef.getSequencer();
            const int current = seq.isRecOn() ? seq.getRecStep() : selectedStep;
            const int length = seq.getTrackLength();
            const int limit = current < length ? length : SEQ303_STEP_MAX;
            const int next = current + 1 < limit ? current + 1 : 0;
            const int slot = next / PatternText303::stepsPerRow;
            if (slot != visibleSlot && seq.isRunning() && ! seq.isRecOn())
                followSlot.setToggleState (false, juce::dontSendNotification);
            showPatternSlot (slot);
            selectStepFromSelector (next);
        }
        return true;
    }

    // In a plugin host, space belongs to the host transport unless we run our own clock.
    const bool standalone = processorRef.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    if (! standalone && static_cast<int>(*valueTreeState.getRawParameterValue("seqSyncMode")) != 0)
        return false;

    // Shift+Space drives the sequencer command channel, like the Play button: the
    // seqPlayState parameter can be stale when the host/note/MIDI started it.
    auto& seq = processorRef.getSequencer();
    if (seq.isRunning() || seq.isMidiJoinPending())
        processorRef.seqCommand (JC303::SeqCommand::Stop);
    else if (seq.getSyncMode() == AcidSequencer303::SyncMode::Internal || seq.getClockAlive())
        processorRef.seqCommand (JC303::SeqCommand::Play);
    return true;
}

bool JC303Editor::keyStateChanged (bool isKeyDown)
{
    if (! isKeyDown)
    {
        if (! juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::spaceKey))
            spaceHeld = false;
        for (size_t i = 0; i < computerNoteKeys.size(); ++i)
            if (! juce::KeyPress::isKeyCurrentlyDown (computerNoteKeys[i]))
                computerNoteHeld[i] = false;
    }
    return false;
}

void JC303Editor::focusOfChildComponentChanged (FocusChangeType)
{
    if (! hasKeyboardFocus (true))
    {
        spaceHeld = false;
        computerNoteHeld.fill (false);
    }
}

//==============================================================================
void JC303Editor::paint (juce::Graphics& g)
{
    auto content = getLocalBounds();
    auto status = content.removeFromBottom (statusHeight);
    const auto panel = content.withHeight (panelHeight);
    // opaque base layer
    juce::Image background = ImageCache::getFromMemory (BinaryData::jc303guibackground_png, BinaryData::jc303guibackground_pngSize);
    g.drawImage (background, panel.toFloat());

    // transparent detail layer on top
    juce::Image overlay = ImageCache::getFromMemory (BinaryData::jc303gui_png, BinaryData::jc303gui_pngSize);
    g.drawImage (overlay, panel.toFloat());

    g.setColour (juce::Colour (0xffc7c7c9));
    g.fillRect (0, 407, getWidth(), panelHeight - 407);

    g.setColour (juce::Colour (0xff222226));
    g.setFont (12.0f);
    const auto rowLabel = [&] (const char* text, const juce::Component& firstButton)
    {
        g.drawText (text, 2, firstButton.getBounds().getCentreY() - 6,
                    firstButton.getX() - 6, 12, juce::Justification::centredRight, false);
    };
    rowLabel ("Step", *stepSelectors[0]);
    rowLabel ("Rest", *seqStepButtons[0]);
    rowLabel ("Accent", *seqAccentButtons[0]);
    rowLabel ("Slide", *seqSlideButtons[0]);

    g.setColour (juce::Colour (0xff222226));
    g.fillRect (status);
    g.fillRect (0, panelHeight, getWidth(), importHeight);
    if (importHeight > 0)
    {
        g.setColour (juce::Colour (0xff303039));
        g.fillRect (0, panelHeight, getWidth(), importHeight / 2);
    }
    g.setColour (juce::Colour (0xff66666a));
    g.drawHorizontalLine (status.getY(), 0.0f, static_cast<float> (status.getWidth()));

    auto items = status.reduced (12, 0);
    g.setFont (12.0f);
    g.setColour (juce::Colour (0xffdedee0));
    g.drawText ("MIDI IN", items.removeFromLeft (52), juce::Justification::centredLeft);
    const auto indicator = [&] (const char* title, int width, bool on, juce::Colour active)
    {
        auto item = items.removeFromLeft (width);
        const auto dot = item.removeFromLeft (16).toFloat().withSizeKeepingCentre (7.0f, 7.0f);
        g.setColour (on ? active : juce::Colour (0xff515158));
        g.fillEllipse (dot);
        g.setColour (on ? juce::Colour (0xfff4f4f5) : juce::Colour (0xffadadb2));
        g.drawText (title, item, juce::Justification::centredLeft);
    };
    indicator ("Clock", 60, midiLights.clock, juce::Colour (0xff73e197));
    indicator ("Start", 58, midiLights.start, juce::Colour (0xffffad55));
    indicator ("Downbeat", 86, midiLights.downbeat, juce::Colour (0xff78d3ff));
    g.setColour (juce::Colour (0xff78d3ff));
    tempoBounds = items.removeFromLeft (86);
    g.drawText (tempoLabel, tempoBounds, juce::Justification::centredLeft);
    const juce::String beat = midiLights.beat
        ? "Beat " + juce::String (midiLights.beat) + "/" + juce::String (midiLights.cycle)
        : "Beat --";
    if (midiLights.beat == 1) g.setColour (juce::Colour (0xffff6767));
    g.drawText (beat, items.removeFromLeft (94), juce::Justification::centredLeft);
}

void JC303Editor::mouseDown (const juce::MouseEvent& event)
{
    const auto& seq = processorRef.getSequencer();
    if (! tempoBounds.contains (event.getPosition())
        || seq.getSyncMode() != AcidSequencer303::SyncMode::Internal
        || event.mods.isLeftButtonDown() == event.mods.isRightButtonDown())
        return;

    if (auto* tempo = valueTreeState.getParameter ("seqTempo"))
    {
        const auto delta = event.mods.isRightButtonDown() ? -1.0f : 1.0f;
        const auto next = tempo->getNormalisableRange().snapToLegalValue (seq.getTempo() + delta);
        tempo->beginChangeGesture();
        tempo->setValueNotifyingHost (tempo->convertTo0to1 (next));
        tempo->endChangeGesture();
    }
}

void JC303Editor::parentHierarchyChanged()
{
    juce::AudioProcessorEditor::parentHierarchyChanged();
    if (processorRef.wrapperType != juce::AudioProcessor::wrapperType_Standalone) return;
    if (auto* window = findParentComponentOfClass<juce::DocumentWindow>())
    {
        window->juce::Component::addAndMakeVisible (patternMenu);
        patternMenu.setBounds (74, 6, 90, juce::jmax (18, window->getTitleBarHeight() - 8));
    }
}

void JC303Editor::choosePatterns (bool save)
{
    using Browser = juce::FileBrowserComponent;
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    patternChooser = std::make_unique<juce::FileChooser> (
            save ? "Export patterns 1-8" : "Import patterns 1-8",
            save ? folder.getChildFile ("Patterns.jc303") : folder, "*.jc303");
    const juce::Component::SafePointer<JC303Editor> editor (this);
    const int flags = save ? Browser::saveMode | Browser::warnAboutOverwriting : Browser::openMode;
    patternChooser->launchAsync (flags | Browser::canSelectFiles,
            [editor, save] (const juce::FileChooser& chooser)
            {
                if (editor == nullptr) return;
                auto file = chooser.getResult();
                if (file == juce::File()) return;
                auto& seq = editor->processorRef.getSequencer();
                if (save)
                {
                    if (! file.hasFileExtension ("jc303"))
                    {
                        file = file.getSiblingFile (file.getFileName() + ".jc303");
                        if (file.exists())
                        {
                            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                    "Export patterns", "File exists. Select the .jc303 file to overwrite it.");
                            return;
                        }
                    }
                    const auto bytes = PatternBank303::encode (seq);
                    if (file.replaceWithData (bytes.getData(), bytes.getSize())) return;
                }
                else
                {
                    juce::MemoryBlock bytes;
                    if (file.getSize() == PatternBank303::fileSize && file.loadFileAsData (bytes)
                        && PatternBank303::load (seq, bytes))
                    {
                        editor->processorRef.updateHostDisplay (
                                juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
                        return;
                    }
                }
                juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                        save ? "Export patterns" : "Import patterns",
                        save ? "Cannot write pattern bank." : "Cannot read this .jc303 pattern bank.");
            });
}

void JC303Editor::showTuningMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader(processorRef.getTuningName());
    // The async menu outlives this editor if the host closes the window while it is open.
    const auto editorSaver = juce::Component::SafePointer<JC303Editor>(this);
    menu.addItem("Load .tun...", [editorSaver] { if (auto* editor = editorSaver.getComponent()) editor->chooseTuningFile(); });
    menu.addItem("Reset to 12-TET", processorRef.isCustomTuningActive(), false, [editorSaver] { if (auto* editor = editorSaver.getComponent()) editor->processorRef.resetTuning(); });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(tuningSlider));
}

void JC303Editor::chooseTuningFile()
{
    tuningFileChooser = std::make_unique<juce::FileChooser>("Load AnaMark tuning", juce::File(), "*.tun");
    const auto editorSaver = juce::Component::SafePointer<JC303Editor>(this);
    tuningFileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [editorSaver] (const juce::FileChooser& chooser)
        {
            auto* editor = editorSaver.getComponent();
            const auto file = chooser.getResult();
            if (editor == nullptr || file == juce::File())
                return;
            juce::String error;
            if (! editor->processorRef.loadTuningFile(file, error))
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                       "Tuning load failed",
                                                       file.getFileName() + "\n\n" + error);
        });
}

void JC303Editor::resized()
{
    setControlsLayout();
}

void JC303Editor::timerCallback()
{
   #ifdef JC303_HEADPHONES
    updatePhones();
   #endif
   #if JUCE_LINUX
    const bool active = importHeight && getTopLevelComponent()->hasKeyboardFocus (true);
    if (active && !wasActive) requestMelody (false, "0");
    wasActive = active;
    auto& transport = processorRef.getSequencer();
    if (waitingForOne && ! transport.importPending())
    {
        waitingForOne = false;
        processorRef.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
        melodyStatus.setText (lockedSource >= 0 ? "Locked" : "Imported", juce::dontSendNotification);
    }
    const auto window = transport.importWindow();
    if (window != lastWindow)
    {
        lastWindow = window;
        if (lockedSource >= 0 && transport.isRunning() && ! readingMelody && ! waitingForOne)
            fetchImport (lockedSource);
    }
   #endif
    const auto lights = processorRef.getMidiInputLights();
    auto& seq = processorRef.getSequencer();
    const bool syncing = seq.getNumberedSync();
    const auto mode = seq.getSyncMode();
    const auto bpm = syncing || mode == AcidSequencer303::SyncMode::MidiClock
        ? (lights.clock ? processorRef.midiBpm() : 0.f)
        : mode == AcidSequencer303::SyncMode::Host ? processorRef.hostTempo() : seq.getTempo();
    const juce::String label = bpm > 0 && std::isfinite (bpm) ? juce::String (bpm, 2) + " BPM" : "--.-- BPM";
    if (! (lights == midiLights) || label != tempoLabel)
    {
        tempoLabel = label;
        midiLights = lights;
        repaint (getLocalBounds().removeFromBottom (statusHeight));
    }
    numberedSync.setToggleState (syncing, juce::dontSendNotification);
    const bool syncLocked = seq.isNumberedSyncLocked();
    const juce::String syncLabel = ! syncing ? "Sync" : syncLocked ? "Sync: Locked"
                                                                                 : "Sync: Waiting";
    if (numberedSync.getButtonText() != syncLabel)
    {
        numberedSync.setColour (juce::TextButton::buttonOnColourId,
                                juce::Colour (syncLocked ? 0xff60efac : 0xffffbf54));
        numberedSync.setButtonText (syncLabel);
    }
    const juce::String clockLabel = mode == AcidSequencer303::SyncMode::Internal ? "Clock: Internal"
                                  : mode == AcidSequencer303::SyncMode::MidiClock ? "Clock: MIDI"
                                                                                : "Clock: Host";
    if (quickClock.getButtonText() != clockLabel)
        quickClock.setButtonText (clockLabel);
    if (menuPage == nullptr)
        return;
    menuPage->handleParameterChanges();
    menuPage->refreshAction();
    menuPage->syncAssignablesFromState();
    const auto scaleName = processorRef.isCustomTuningActive() ? processorRef.getTuningName() : juce::String();
    if (tuningScaleLabel->getText() != scaleName)
        tuningScaleLabel->setText(scaleName, juce::dontSendNotification);

    const int length = seq.getTrackLength();
    const bool playing = seq.isRunning();
    const bool playingOrArmed = playing || syncing || seq.isMidiJoinPending();
    if (seqPlayButton->getToggleState() != playingOrArmed)
        seqPlayButton->setToggleState(playingOrArmed, juce::dontSendNotification);
    seqPlayButton->setSecondary(playing && seq.getReversePlayback());
    const int currentStep = static_cast<int>(seq.getCurrentStep());

    const int stepsPerSlot = PatternText303::stepsPerRow;
    const int playingSlot = currentStep / stepsPerSlot;
    const int count = (length + stepsPerSlot - 1) / stepsPerSlot;
    if (!loopLength.isMouseButtonDown())
        loopLength.setValue (count, juce::dontSendNotification);

    // in rec mode the engine owns the record cursor — mirror it for display
    if (seq.isRecOn())
    {
        showPatternSlot (seq.getRecStep() / stepsPerSlot);
        selectedStep = seq.getRecStep();
    }
    else if (playing && followSlot.getToggleState() && selectedStep / stepsPerSlot != playingSlot)
        showPatternSlot (playingSlot);

    for (int slot = 0; slot < PatternText303::rowCount; ++slot)
    {
        auto& button = patternSlots[slot];
        button.setToggleState (selectedStep / stepsPerSlot == slot, juce::dontSendNotification);
        button.setColour (juce::TextButton::textColourOffId, playing && slot == playingSlot
                           ? juce::Colours::yellow : slot < count ? juce::Colours::white : juce::Colours::grey);
        button.setColour (juce::TextButton::textColourOnId, playing && slot == playingSlot
                           ? juce::Colours::yellow : juce::Colours::white);
    }

    const bool blinkOn = ((juce::Time::getMillisecondCounter() / 250) & 1) != 0;

    const int first = selectedStep / stepsPerSlot * stepsPerSlot;
    for (int i = first; i < first + stepsPerSlot; ++i)
    {
        const bool isCurrent = playing && i == currentStep;
        const bool isSelected = i == selectedStep;

        // LED indicates the active pattern length + the selected step (blinking);
        // note/rest and the per-step flags are shown by the buttons below/above. The
        // playing current step is state 2 (overrides the blink).
        // Two playheads: red = the step playing, amber = the step whose pitch is sounding
        // (Pitch Rotate / Pitch Length move it). Red wins when they coincide.
        const bool isPitchPlayhead = playing && i == seq.getPitchPlayhead();
        const int ledState = isCurrent ? 2
                           : isPitchPlayhead ? SequencerStepSelector::kPitchPlayhead
                           : ((isSelected && blinkOn) || (!isSelected && i < length) ? 1 : 0);
        stepSelectors[i]->setState(ledState);

        // note step button: ON == note active, rest == OFF
        const bool noteOn = seq.stepOn(i);
        if (seqStepButtons[i]->getToggleState() != noteOn)
            seqStepButtons[i]->setToggleState(noteOn, juce::dontSendNotification);
        seqStepButtons[i]->setSecondary(noteOn && seq.reverseOn(i));

        // stored pitch name: black on a lit note step, dim on a rest (what it plays if switched on);
        // DAW octave numbering (middle C = C3), matching the keyboard; steps start at C0
        const auto noteName = juce::MidiMessage::getMidiNoteName(seq.getRawNote(i), true, true, 3);
        const auto noteColour = noteOn ? juce::Colours::black : juce::Colour(0xff7a7a7a);
        if (seqStepNoteLabels[i]->getText() != noteName)
            seqStepNoteLabels[i]->setText(noteName, juce::dontSendNotification);
        if (seqStepNoteLabels[i]->findColour(juce::Label::textColourId) != noteColour)
            seqStepNoteLabels[i]->setColour(juce::Label::textColourId, noteColour);

        // per-step accent and slide/tie toggles: ON == flag active, blue == mute / hammer
        // (steps beyond the active pattern length show OFF, but stay editable). The shared
        // toggle shows slide or hammer on a note step and tie on a rest.
        constexpr int kBlue = SequencerStepSelector::kSecondary;
        const bool noteStep  = seq.stepOn(i);
        const int accentState = seq.accentOn(i) ? 1 : seq.stepMuteOn(i) ? kBlue : 0;
        const int slideState  = ! noteStep ? (seq.tieOn(i) ? 1 : 0)
                              : seq.slideOn(i) ? 1 : seq.hammerOn(i) ? kBlue : 0;
        seqAccentButtons[i]->setState(accentState);
        seqSlideButtons[i]->setState(slideState);
    }

    updateKeyboardForSelectedStep();

    // A host can load a preset from another bank (CLAP's preset-load), which switches the bank
    // under the window: list the new bank's presets, as the window's own bank switch does.
    if (currentPresetBank() != shownPresetBank)
    {
        shownPresetBank = currentPresetBank();
        menuPage->refreshPresetOptions();
    }
}

void JC303Editor::updateKeyboardForSelectedStep()
{
    const uint8_t rawNote = processorRef.getSequencer().getRawNote(selectedStep);
    if (processorRef.getSequencer().stepOn(selectedStep))
    {
        if (rawNote < seqKeyboard->getStartNote() || rawNote > seqKeyboard->endNote())
            seqKeyboard->setStartNote((rawNote / 12) * 12);
        seqKeyboard->showNote(rawNote);
    }
    else
    {
        // rest: no octave to follow — keep the pitch class at the current octave
        seqKeyboard->showNote(seqKeyboard->getStartNote() + (rawNote % 12));
    }
}

void JC303Editor::selectStepFromSelector(int step)
{
    auto& seq = processorRef.getSequencer();
    selectedStep = juce::jlimit (0, SEQ303_STEP_MAX - 1, step);
    if (seq.isRecOn())
        seq.setRecStep(static_cast<uint8_t>(selectedStep));
    if (seq.stepOn (selectedStep))
        seqKeyboard->setStartNote (seq.getRawNote (selectedStep) / 12 * 12);
    grabKeyboardFocus();
    updateKeyboardForSelectedStep();
}
void JC303Editor::showPatternSlot (int slot)
{
    const int steps = PatternText303::stepsPerRow;
    slot = juce::jlimit (0, PatternText303::rowCount - 1, slot);
    selectedStep = slot * steps + selectedStep % steps;
    if (slot == visibleSlot)
        return;
    visibleSlot = slot;
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        const bool visible = i / steps == slot;
        seqStepButtons[i]->setVisible (visible);
        seqStepNoteLabels[i]->setVisible (visible);
        stepSelectors[i]->setVisible (visible);
        seqAccentButtons[i]->setVisible (visible);
        seqSlideButtons[i]->setVisible (visible);
    }
}
juce::Slider* JC303Editor::createKnob(const juce::String& knobType, bool useModLookAndFeel,
                                      const juce::String& label, KnobAction rightClick)
{
    struct ShortcutKnob final : juce::Slider
    {
        explicit ShortcutKnob(KnobAction action) : shortcut(std::move(action)) {}
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) shortcut(*this, e.mods.isShiftDown());
            else juce::Slider::mouseDown(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (!e.mods.isPopupMenu()) juce::Slider::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            if (!e.mods.isPopupMenu()) juce::Slider::mouseUp(e);
        }
        void mouseDoubleClick(const juce::MouseEvent& e) override
        {
            if (!e.mods.isPopupMenu()) juce::Slider::mouseDoubleClick(e);
        }
        KnobAction shortcut;
    };
    juce::Slider* slider = rightClick ? new ShortcutKnob(std::move(rightClick)) : new juce::Slider();
    slider->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);

    if (useModLookAndFeel)
    {
        slider->setLookAndFeel(&modKnobLookAndFeel);
    }
    else if (knobType == "small")
    {
        slider->setLookAndFeel(&modKnobLookAndFeel);
    }
    else
    {
        slider->setLookAndFeel(&knobLookAndFeel);
    }

    slider->setTextBoxStyle(juce::Slider::TextEntryBoxPosition::NoTextBox, true, 0, 0);

    // adjust our start and end point for knob
    slider->setRotaryParameters(0, 5.3, true);

    if (label.isNotEmpty())
    {
        auto* labelComponent = new AttachedLabel(juce::Justification::centredTop, true);
        labelComponent->setText(label, juce::dontSendNotification);
        labelComponent->setFont(juce::Font(16.0f));
        labelComponent->attachToComponent(slider, true);
    }

    return slider;
}

SwitchButton* JC303Editor::createSwitch()
{
    auto* button = new SwitchButton();
    button->setClickingTogglesState(false);

    return button;
}

SequencerStepSelector* JC303Editor::createMenuSwitch(SequencerStepSelector::Mode mode, const juce::String& label)
{
    auto* button = new SequencerStepSelector(mode, label);
    return button;
}

void JC303Editor::selectMenu(int mode)
{
    menuMode = mode;

    menuPresetButton->setState(mode == 0 ? 1 : 0);
    menuOverdriveButton->setState(mode == 1 ? 1 : 0);
    menuModButton->setState(mode == 2 ? 1 : 0);
    menuSeqButton->setState(mode == 3 ? 1 : 0);

    menuPage->selectPage(mode);
}

SwitchStepSeqButton* JC303Editor::createSwitchStepSeq(SwitchStepSeqButton::Mode mode, SwitchStepSeqButton::Size size)
{
    auto* button = new SwitchStepSeqButton(mode, size);
    return button;
}

juce::Label* JC303Editor::createSeqButtonLabel(const juce::String& text)
{
    auto* label = new juce::Label();
    label->setText(text, juce::dontSendNotification);
    label->setJustificationType(juce::Justification::centred);
    label->setFont(juce::Font(12.0f));
    label->setMinimumHorizontalScale(0.5f);
    label->setColour(juce::Label::textColourId, juce::Colours::black);
    label->setColour(juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    label->setEditable(false);
    label->setInterceptsMouseClicks(false, false);
    return label;
}

juce::Slider* JC303Editor::createModKnob(const juce::String& label)
{
    auto* slider = new juce::Slider();
    slider->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider->setLookAndFeel(&modKnobLookAndFeel);
    slider->setTextBoxStyle(juce::Slider::TextEntryBoxPosition::NoTextBox, true, 0, 0);
    slider->setRotaryParameters(0, 5.3, true);

    auto* labelComponent = new AttachedLabel();
    labelComponent->setText(label, juce::dontSendNotification);
    labelComponent->setJustificationType(juce::Justification::centredTop);
    labelComponent->setColour(juce::Label::textColourId, juce::Colours::black);
    labelComponent->attachToComponent(slider, true);

    return slider;
}

AssignableSlider* JC303Editor::createAssignableSlider(const juce::String& label, juce::Label*& labelOut)
{
    auto* slider = new AssignableSlider();
    slider->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider->setLookAndFeel(&knobLookAndFeel);
    slider->setTextBoxStyle(juce::Slider::TextEntryBoxPosition::NoTextBox, true, 0, 0);
    slider->setRotaryParameters(0, 5.3, true);

    auto* labelComponent = new AttachedLabel(juce::Justification::centredTop, true);
    labelComponent->setText(label, juce::dontSendNotification);
    labelComponent->setJustificationType(juce::Justification::centredTop);
    labelComponent->setColour(juce::Label::textColourId, juce::Colours::black);
    labelComponent->attachToComponent(slider, true);
    labelOut = labelComponent;
    labelComponent->setFont(juce::Font(16.0f));

    return slider;
}

void JC303Editor::setControlsLayout()
{
    // Set the bounds and other properties for each gui component
    const int sliderLargeSize = 70;
    const int sliderMediumSize = 60;
    const int sliderSmallSize = 30;
    const int switchWidth = 30;
    const int switchHeight = 30;
    //const int ledWidth = 15;
    //const int ledHeight = 15;
    const int displayMenuWidth = 260;
    const int selectModelHeight = 130;
    const float seqPlayButtonWidth = 55; //100 / 2;
    const float seqPlayButtonHeight = (70 / 2) + 15;
    // clear/rec/rest are square buttons whose visible height matches the play
    // button's rendered face: play draws its 78x48 artwork frame at width 55,
    // so its face is 55 x (48/78*55) ~ 34px tall.
    const float seqSquareButtonSize = seqPlayButtonWidth * (48.0f / 78.0f);
    const float seqSmallButtonWidth = 60 / 2;
    const float seqSmallButtonHeight = 36 / 2;
    const float seqMediumButtonWidth = 36 / 2;
    const float seqMediumButtonHeight = 70 / 2;

    // knob positioning location
    // first row
    // tuning far left, as on the TB-303 panel
    pair<int, int> tuningLocation = {45, 80};
    pair<int, int> waveFormLocation = {156, 80};
    pair<int, int> cutoffFreqLocation = {267, 80};
    pair<int, int> resonanceLocation = {378, 80};
    pair<int, int> envelopeLocation = {489, 80};
    pair<int, int> decayLocation = {600, 80};
    pair<int, int> accentLocation = {722, 80};
    pair<int, int> volumeLocation = {840, 80};
    // MODs knobs row
    //pair<int, int> normalDecayLocation = {147, 380};
    //pair<int, int> accentDecayLocation = {208, 380};
    //pair<int, int> feedbackFilterLocation = {269, 380};
    //pair<int, int> softAttackLocation = {330, 380};
    //pair<int, int> slideTimeLocation = {391, 380};
    //pair<int, int> sqrDriverLocation = {452, 380};
    // MODs switch
    pair<int, int> switchLocation = {563, 220};
    //pair<int, int> modLedLocation = {566, 243};
    // overdrive
    pair<int, int> overdriveLevelLocation = {718, 205};
    pair<int, int> overdriveDryWetLocation = {838, 205};
    // overdrive switch
    pair<int, int> overdriveSwitchLocation = {794, 220};
    //pair<int, int> overdriveLedLocation = {856, 243};
    pair<int, int> displayMenuLocation = {60, 210};

    // generative sequencer controls (top row, left to right)
    pair<int, int> seqPlayButtonLocation = {470, 350};
    pair<int, int> seqClearButtonLocation = {535, 350};
    pair<int, int> seqRecButtonLocation = {578, 350};
    pair<int, int> seqRestButtonLocation = {621, 350};

    pair<int, int> seqGenerateButtonLocation = {45, 358};
    pair<int, int> seqGenerativeFillLocation = {89, 360};
    pair<int, int> seqGenerativeAccentProbabilityLocation = {129, 360};
    pair<int, int> seqGenerativeSlideProbabilityLocation = {169, 360};
    pair<int, int> seqGenerativeTieProbabilityLocation = {209, 360};
    pair<int, int> numberOfTonesLocation = {249, 360};
    pair<int, int> lowerNoteLocation = {289, 360};
    pair<int, int> rangeNoteLocation = {329, 360};

    //pair<int, int> seqLengthLocation = {200, 390};

    pair<int, int> keyboardLocation = {672, 335};

    // LFO controls
    //pair<int, int> lfoDepthLocation = {680, 20};
    //pair<int, int> lfoRateLocation = {720, 20};
    //pair<int, int> lfoWaveformLocation = {680, 60};
    //pair<int, int> lfoDestinationLocation = {720, 60};

// step toggles (note/rest editing), display LEDs above,and per-step
    // accent and slide/tie micro toggles below (click-to-select LEDs)
    const int switchStepWidth =  45;
    const int switchStepHeight =  26;
    const int switchStepGap =  8;
    const int switchStepX0 =  44;   // x of the first step toggle
    const int stepToggleY =  459;
    const int ledWidth = switchStepWidth;
    const int ledHeight =  16;
    const int ledY = stepToggleY - ledHeight - 1;   // just above the step toggles
    const int microButtonHeight =  10;
    const int microButtonGap    =  1;
    const int accentButtonY     = stepToggleY + switchStepHeight + microButtonGap;   // just below the step toggles
    const int slideButtonY      = accentButtonY + (microButtonHeight + microButtonGap);
    // menu navigation controls (top row), same width/aspect as the step selector
    // buttons: width = switchStepWidth, height keeps the step-selector art frame
    // aspect (62x34), 2px gaps between buttons
    const int menuButtonWidth = switchStepWidth;
    const int menuButtonHeight = menuButtonWidth * 34 / 62 + 16;
    const int menuNavY = 285;

    pair<int, int> menuKnobLocation = {376, 205};

    pair<int, int> modKnob1Location = {487, 205};
    pair<int, int> modKnob2Location = {608, 205};

    // menu navigation controls (top row)
    {
        SequencerStepSelector* menuNav[8] = { menuPresetButton, menuOverdriveButton, menuModButton, menuSeqButton,
                                              menuPrevButton,   menuNextButton,      menuDecButton,  menuIncButton };
        // first 6 stay where they are
        for (int k = 0; k < 6; ++k)
        {
            const int stepX = 50 + k * (menuButtonWidth + 2);
            menuNav[k]->setBounds(stepX, menuNavY, menuButtonWidth, menuButtonHeight);
        }
        // last 2 (dec/inc) centered on the menu knob
        const int pairStartX = menuKnobLocation.first + sliderMediumSize / 2 - menuButtonWidth - 1;
        for (int k = 6; k < 8; ++k)
        {
            const int stepX = pairStartX + (k - 6) * (menuButtonWidth + 2);
            menuNav[k]->setBounds(stepX, menuNavY, menuButtonWidth, menuButtonHeight);
        }
    }
    menuKnob->setBounds(menuKnobLocation.first, menuKnobLocation.second, sliderMediumSize, sliderMediumSize);
    modAssign1->setBounds(modKnob1Location.first, modKnob1Location.second, sliderMediumSize, sliderMediumSize);
    modAssign2->setBounds(modKnob2Location.first, modKnob2Location.second, sliderMediumSize, sliderMediumSize);

    // large knobs
    waveformSlider->setBounds(waveFormLocation.first, waveFormLocation.second, sliderMediumSize, sliderMediumSize);
    volumeSlider->setBounds(volumeLocation.first, volumeLocation.second, sliderMediumSize, sliderMediumSize);
    // medium knobs
    tuningSlider->setBounds(tuningLocation.first, tuningLocation.second, sliderMediumSize, sliderMediumSize);
    tuningScaleLabel->setBounds(tuningLocation.first - 30, tuningLocation.second + sliderMediumSize + 24, sliderMediumSize + 60, 14);   // below the TUNING label
    cutoffFreqSlider->setBounds(cutoffFreqLocation.first, cutoffFreqLocation.second, sliderMediumSize, sliderMediumSize);
    resonanceSlider->setBounds(resonanceLocation.first, resonanceLocation.second, sliderMediumSize, sliderMediumSize);
    envelopModSlider->setBounds(envelopeLocation.first, envelopeLocation.second, sliderMediumSize, sliderMediumSize);
    decaySlider->setBounds(decayLocation.first, decayLocation.second, sliderMediumSize, sliderMediumSize);
    accentSlider->setBounds(accentLocation.first, accentLocation.second, sliderMediumSize, sliderMediumSize);
    // MODs, small knobs, switch
    //normalDecaySlider->setBounds(normalDecayLocation.first, normalDecayLocation.second, sliderSmallSize, sliderSmallSize);
    //accentDecaySlider->setBounds(accentDecayLocation.first, accentDecayLocation.second, sliderSmallSize, sliderSmallSize);
    //feedbackFilterSlider->setBounds(feedbackFilterLocation.first, feedbackFilterLocation.second, sliderSmallSize, sliderSmallSize);
    //softAttackSlider->setBounds(softAttackLocation.first, softAttackLocation.second, sliderSmallSize, sliderSmallSize);
    //slideTimeSlider->setBounds(slideTimeLocation.first, slideTimeLocation.second, sliderSmallSize, sliderSmallSize);
    //sqrDriverSlider->setBounds(sqrDriverLocation.first, sqrDriverLocation.second, sliderSmallSize, sliderSmallSize);
    switchModButton->setBounds(switchLocation.first, switchLocation.second, switchWidth, switchHeight);
    //ledModButton->setBounds(modLedLocation.first, modLedLocation.second, ledWidth, ledHeight);
    // overdrive
    overdriveLevelSlider->setBounds(overdriveLevelLocation.first, overdriveLevelLocation.second, sliderMediumSize, sliderMediumSize);
    overdriveDryWetSlider->setBounds(overdriveDryWetLocation.first, overdriveDryWetLocation.second, sliderMediumSize, sliderMediumSize);
    switchOverdriveButton->setBounds(overdriveSwitchLocation.first, overdriveSwitchLocation.second, switchWidth, switchHeight);
    //ledOverdriveButton ->setBounds(overdriveLedLocation.first, overdriveLedLocation.second, ledWidth, ledHeight);
    if (menuPage != nullptr)   // resized() must not outlive the page during teardown
        menuPage->setBounds(displayMenuLocation.first, displayMenuLocation.second, displayMenuWidth, selectModelHeight);

    seqKeyboard->setBounds(keyboardLocation.first, keyboardLocation.second, 210, 66);

    // generative sequencer controls
    seqPlayButton->setBounds(seqPlayButtonLocation.first, seqPlayButtonLocation.second,
                             seqPlayButtonWidth, seqPlayButtonHeight);
    seqGenerativeFillSlider->setBounds(seqGenerativeFillLocation.first, seqGenerativeFillLocation.second, sliderSmallSize, sliderSmallSize);
    seqGenerativeAccentProbabilitySlider->setBounds(seqGenerativeAccentProbabilityLocation.first, seqGenerativeAccentProbabilityLocation.second, sliderSmallSize, sliderSmallSize);
    seqGenerativeSlideProbabilitySlider->setBounds(seqGenerativeSlideProbabilityLocation.first, seqGenerativeSlideProbabilityLocation.second, sliderSmallSize, sliderSmallSize);
    seqGenerativeTieProbabilitySlider->setBounds(seqGenerativeTieProbabilityLocation.first, seqGenerativeTieProbabilityLocation.second, sliderSmallSize, sliderSmallSize);
    numberOfTonesSlider->setBounds(numberOfTonesLocation.first, numberOfTonesLocation.second, sliderSmallSize, sliderSmallSize);
    lowerNoteSlider->setBounds(lowerNoteLocation.first, lowerNoteLocation.second, sliderSmallSize, sliderSmallSize);
    rangeNoteSlider->setBounds(rangeNoteLocation.first, rangeNoteLocation.second, sliderSmallSize, sliderSmallSize);
seqGenerateButton->setBounds(seqGenerateButtonLocation.first, seqGenerateButtonLocation.second,
                                 seqSquareButtonSize, seqSquareButtonSize);
    // "gen" row label: right-aligned, left of the button, vertically centred on it
    {
        const int labelGap = 2;
        const int genLabelH = 16;
        const int genLabelW = 12 + (int) juce::TextLayout::getStringWidth(juce::Font(12.0f), "gen");
        seqGenerateButtonLabel->setBounds(seqGenerateButtonLocation.first - labelGap - genLabelW,
                                          seqGenerateButtonLocation.second + (int) (seqSquareButtonSize - genLabelH) / 2,
                                          genLabelW, genLabelH);
    }
    seqClearButton->setBounds(seqClearButtonLocation.first, seqClearButtonLocation.second,
                              seqSquareButtonSize, seqSquareButtonSize);
    seqRecButton->setBounds(seqRecButtonLocation.first, seqRecButtonLocation.second,
                            seqSquareButtonSize, seqSquareButtonSize);
    seqRestButton->setBounds(seqRestButtonLocation.first, seqRestButtonLocation.second,
                             seqSquareButtonSize, seqSquareButtonSize);
    // labels sit on one row, just under the square buttons' face height
    const float seqButtonLabelY = seqPlayButtonLocation.second + seqSquareButtonSize + 6;
    auto placeLabel = [&] (juce::Label* label, int x, int width)
    {
        const int textWidth = (int) juce::TextLayout::getStringWidth(juce::Font(12.0f), label->getText()) + 20;
        label->setBounds(x + (width - textWidth) / 2, (int) seqButtonLabelY, textWidth, 16);
    };
    placeLabel(seqPlayButtonLabel, seqPlayButtonLocation.first, (int) seqPlayButtonWidth);
    placeLabel(seqClearButtonLabel, seqClearButtonLocation.first, (int) seqSquareButtonSize);
    placeLabel(seqRecButtonLabel, seqRecButtonLocation.first, (int) seqSquareButtonSize);
    placeLabel(seqRestButtonLabel, seqRestButtonLocation.first, (int) seqSquareButtonSize);
    // generative sequencer new controls
    //seqLengthSlider->setBounds(seqLengthLocation.first, seqLengthLocation.second, sliderSmallSize, sliderSmallSize);
    // LFO controls
    //lfoWaveformSlider->setBounds(lfoWaveformLocation.first, lfoWaveformLocation.second, sliderSmallSize, sliderSmallSize);
    //lfoRateSlider->setBounds(lfoRateLocation.first, lfoRateLocation.second, sliderSmallSize, sliderSmallSize);
    //lfoDepthSlider->setBounds(lfoDepthLocation.first, lfoDepthLocation.second, sliderSmallSize, sliderSmallSize);
    //lfoDestinationSlider->setBounds(lfoDestinationLocation.first, lfoDestinationLocation.second, sliderSmallSize, sliderSmallSize);

    for (int slot = 0; slot < PatternText303::rowCount; ++slot)
        patternSlots[slot].setBounds (44 + 48 * slot, 410, 42, 23);
    loopLabel.setBounds (438, 410, 69, 23);
    loopLength.setBounds (507, 410, 102, 23);
    followSlot.setBounds (611, 410, 68, 23);
    transposeUp.setBounds (680, 410, 24, 23);
    transposeDown.setBounds (706, 410, 24, 23);
    previewPhones.setBounds (733, 410, 195, 23);
    auto statusControls = getLocalBounds().removeFromBottom (statusHeight);
    numberedSync.setBounds (statusControls.removeFromRight (110).reduced (5, 2));
    quickClock.setBounds (statusControls.removeFromRight (115).reduced (5, 2));
    if (phones)
    {
        phonesMenu.setBounds (statusControls.removeFromRight (26).reduced (1, 2));
        phonesButton.setBounds (statusControls.removeFromRight (76).reduced (1, 2));
    }
    melodyStatus.setBounds (statusControls.removeFromRight (phones ? 150 : 220));
    auto imports = juce::Rectangle<int> (8, panelHeight, getWidth() - 16, importHeight);
    auto furnaceRow = imports.removeFromTop (importHeight / 2);
    fromFurnace.setBounds (furnaceRow.removeFromLeft (168).reduced (2, 4));
    auto channelArea = furnaceRow.reduced (6, 0);
    allChannels.setBounds (channelArea.removeFromLeft (46).withHeight (24));
    channelView.setBounds (channelArea);
    for (auto& deck : fromMixxx)
        deck.setBounds (imports.removeFromLeft (112).reduced (2, 4));
    mixxxPart.setBounds (imports.removeFromLeft (124).reduced (2, 4));
    importNext.setBounds (imports.removeFromLeft (73).reduced (1, 4));
    importGlide.setBounds (imports.removeFromLeft (65).reduced (1, 4));
    importAccent.setBounds (imports.removeFromLeft (106).reduced (1, 4));

    // step toggles, display LEDs(just above each toggle)and per-step accent and slide/tie
    // micro toggles (stacked below each toggle)
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        const int column = i % PatternText303::stepsPerRow;
        const int stepX = switchStepX0 + column * (switchStepWidth + switchStepGap) + column / 4 * 3;
        seqStepButtons[i]->setBounds(stepX, stepToggleY, switchStepWidth, switchStepHeight);
        seqStepNoteLabels[i]->setBounds(stepX, stepToggleY, switchStepWidth, switchStepHeight);
        stepSelectors[i]->setBounds(stepX + (switchStepWidth - ledWidth) / 2, ledY, ledWidth, ledHeight);
        seqAccentButtons[i]->setBounds(stepX, accentButtonY, switchStepWidth, microButtonHeight);
        seqSlideButtons[i]->setBounds(stepX, slideButtonY, switchStepWidth, microButtonHeight);
    }

}
