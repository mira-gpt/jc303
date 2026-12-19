// Sequencer tests: pattern generation and gate timing, driven through the real
// AcidSequencer303 against JUCE core (Internal sync, 120 bpm, 48 kHz, 960 PPQN).
// At 120 bpm one 16th-note step is 6000 samples and one 96-PPQN tick is 250.
#include <JuceHeader.h>
#include "AcidSequencer303.h"
#include "PatternBank303.h"
#include "../src/gui/shared/SeqNoteKeys.h"
#include "../src/sequencer/MidiInputStatus303.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (! (cond)) {                                                      \
            std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

static constexpr int kStep = 6000;
static constexpr int kTick = 250;

struct Ev { bool on; int note; int vel; long at; bool mute = false; bool hammer = false; bool reverse = false; double gate = 0.0; PatternText303::Voice voice {}; };

// Runs a sequencer and records the note events it emits.
struct Rig
{
    AcidSequencer303 seq;
    std::vector<Ev>  evs;
    long             pos = 0;
    int              allNotesOffCalls = 0;

    Rig()
    {
        seq.onNoteEvent = [this] (const Acid303Event& e)
        { evs.push_back ({ e.type == Acid303EventType::NoteOn, e.note, e.velocity, pos + e.sampleOffset, e.mute, e.hammer, e.reverse, e.gateSamples, e.voice }); };
        seq.onAllNotesOff = [this] { ++allNotesOffCalls; };
        seq.prepare (48000.0, 960.0);
        seq.setTempo (120.0f);
        seq.clearStepData (true);
    }

    void step (int i, int note, bool accent = false, bool slide = false)
    {
        seq.setStepData (i, static_cast<uint8_t> (note));
        seq.setRest (i, false);
        seq.setAccent (i, accent);
        seq.setSlide (i, slide);
    }

    void run (long samples, int block = 512)
    {
        juce::MidiBuffer empty;
        for (long done = 0; done < samples; done += block)
        {
            seq.processBlock (empty, block, false, 0.0, 120.0);
            pos += block;
        }
    }

    std::vector<Ev> ons() const
    {
        std::vector<Ev> r;
        for (auto& e : evs) if (e.on) r.push_back (e);
        return r;
    }

    // First NoteOff for a note at or after sample `from`; -1 if none.
    long offAfter (int note, long from) const
    {
        for (auto& e : evs) if (! e.on && e.note == note && e.at >= from) return e.at;
        return -1;
    }
};

static void testQuantizedImport()
{
    Rig r;
    r.seq.setTrackLength (32);
    CHECK (r.seq.loadTextRows (1, "C1|D1", 2, true));
    CHECK (! r.seq.importPending());
    r.step (31, 48);
    r.seq.start();
    r.run (kStep, kTick);
    CHECK (r.seq.loadTextRows (1, "E1!|F1", 2, true));
    CHECK (r.seq.importPending());
    r.run (31 * kStep, kTick);
    CHECK (r.seq.importWindow() == 1);
    CHECK (r.seq.importPending());
    r.run (kStep, kTick);
    const auto played = r.ons();
    CHECK (played.size() == 4 && played[0].note == 36 && played[1].note == 38 &&
           played[2].note == 48 && played[3].note == 40 &&
           played[3].at - played[0].at == 32 * kStep && played[3].at - played[2].at == kStep);
    CHECK (! r.seq.importPending() && r.seq.accentOn (0));
    const auto undo = r.seq.undoCount();
    CHECK (r.seq.loadTextRows (1, "G1|A1", 2, true));
    r.seq.cancelImport();
    r.run (32 * kStep, kTick);
    CHECK (r.seq.importWindow() == 2 && r.seq.undoCount() == undo);
    CHECK (r.ons().back().note == 40);
    CHECK (r.seq.loadTextRows (1, "E1!|F1", 2, true));
    r.run (32 * kStep, kTick);
    CHECK (r.seq.undoCount() == undo);
    CHECK (r.seq.loadTextRows (1, "G1|A1", 2, true));
    r.seq.stop();
    CHECK (! r.seq.importPending() && ! r.seq.accentOn (0));
    CHECK (r.seq.undo() && r.seq.accentOn (0));
    r.seq.start();
    r.run (kStep, kTick);
    CHECK (r.seq.loadTextRows (1, "G1 A1|B1", 2, true));
    CHECK (r.seq.applyImportNow());
    CHECK (! r.seq.importPending() && ! r.seq.applyImportNow());
    CHECK (r.seq.isRunning() && ! r.seq.accentOn (0));
    r.run (kStep, kTick);
    CHECK (r.ons().back().note == 45);
    CHECK (r.seq.undo() && r.seq.accentOn (0));
    r.run (32 * kStep, kTick);
    CHECK (r.seq.accentOn (0));
}

static void testTextPattern()
{
    Rig r;
    CHECK (r.seq.loadTextRows (1, "A1!/ A1/ A1 0", 1));
    CHECK (r.seq.stepOn (0) && r.seq.stepOn (1) && r.seq.stepOn (2) && ! r.seq.stepOn (3));
    CHECK (r.seq.slideOn (0) && r.seq.slideOn (1) && ! r.seq.slideOn (2));
    CHECK (r.seq.accentOn (0) && ! r.seq.accentOn (1));
    CHECK (! r.seq.loadTextRows (1, "A1//", 1));
    r.step (0, 40, true, true);
    r.seq.setTrackLength (4);
    CHECK (r.seq.loadTextPattern ("C#4000-0000-0000-0000"));
    CHECK (r.seq.getTrackLength() == 64);
    CHECK (r.seq.stepOn (0) && r.seq.getRawNote (0) == 73);
    CHECK (! r.seq.accentOn (0) && ! r.seq.slideOn (0));
    for (int step = 1; step < 64; ++step)
        CHECK (! r.seq.stepOn (step));
    CHECK (! r.seq.loadTextPattern ("C#4!!"));
    CHECK (! r.seq.loadTextPattern ("C#4000-0000-0000-000B9"));
    CHECK (! r.seq.loadTextPattern ("0000-0000-0000-0000-0"));
    CHECK (r.seq.getRawNote (0) == 73);
    CHECK (! r.seq.isRunning());
    r.seq.start();
    r.run (64 * kStep * 2);
    const auto ons = r.ons();
    CHECK (ons.size() >= 2 && ons[0].note == 73 && ons[1].at - ons[0].at == 64 * kStep);
    CHECK (r.seq.loadTextPattern ("0000-0000-0000-0000"));
    CHECK (! r.seq.stepOn (0) && r.seq.isRunning());
    for (int slots = 1; slots <= 8; ++slots)
    {
        r.seq.setTrackLength (slots * 16);
        CHECK (r.seq.loadTextPattern ("C3", true));
        CHECK (r.seq.getTrackLength() == slots * 16);
    }
}

static void testCopyStepField()
{
    Rig r;
    auto& seq = r.seq;
    using Field = AcidSequencer303::StepField;
    seq.setTrackLength (16);
    constexpr int source = 3 * 16 + 15;
    for (int i = 15; i < 128; i += 16)
    {
        seq.setRest (i, false);
        seq.setStepData (i, 48);
        seq.setAccent (i, i == source);
        seq.setSlide (i, i == source);
        seq.setStepData (i - 1, 55);
    }
    seq.setStepData (source, 72);
    seq.setRest (31, true);
    seq.copyStepFieldToAllPatterns (source, Field::Slide);
    for (int i = 15; i < 128; i += 16)
    {
        CHECK (i == 31 ? seq.tieOn (i) : seq.slideOn (i));
        CHECK (seq.accentOn (i) == (i == source));
        CHECK (seq.getRawNote (i) == (i == source ? 72 : 48));
    }
    CHECK (seq.undo());
    CHECK (! seq.slideOn (15) && ! seq.tieOn (31) && ! seq.slideOn (127));
    CHECK (seq.redo());
    seq.copyStepFieldToAllPatterns (source, Field::Accent);
    seq.copyStepFieldToAllPatterns (source, Field::Note);
    for (int i = 15; i < 128; i += 16)
    {
        CHECK (seq.stepOn (i) && seq.getRawNote (i) == 72);
        CHECK (seq.accentOn (i) && ! seq.tieOn (i));
        CHECK (seq.getRawNote (i - 1) == 55);
    }
    seq.setSlide (source, false);
    seq.copyStepFieldToAllPatterns (source, Field::Slide);
    CHECK (! seq.slideOn (15) && ! seq.slideOn (127) && seq.accentOn (127));
    CHECK (seq.getTrackLength() == 16);
}

static void testClearPatternSlot()
{
    Rig r;
    CHECK (r.seq.loadTextRow (1, "C1"));
    CHECK (r.seq.loadTextRow (2, "YD1!~ E1"));
    CHECK (r.seq.loadTextRow (3, "F1"));
    CHECK (r.seq.loadTextRow (8, "G1"));
    r.seq.setTrackLength (48);
    r.seq.start();
    r.seq.clearPatternSlot (1);
    CHECK (r.seq.isRunning() && r.seq.getTrackLength() == 48);
    CHECK (r.seq.stepOn (0) && r.seq.stepOn (32) && r.seq.stepOn (112));
    for (int step = 16; step < 32; ++step)
        CHECK (! r.seq.stepOn (step) && ! r.seq.accentOn (step));
    TrackData303 data;
    r.seq.copyTrackData (data);
    CHECK (data.step[16].voice.waveform == PatternText303::Waveform::Panel);
    CHECK (data.step[16].voice.drive == PatternText303::Drive::Panel);
    CHECK (r.seq.undo());
    CHECK (r.seq.stepOn (16) && r.seq.accentOn (16) && r.seq.stepOn (17));
}

static void testPatternRowsAndMidiBarJoin()
{
    for (int slots = 1; slots <= 8; ++slots)
    {
        Rig loop;
        loop.seq.setTrackLength (static_cast<uint8_t> (slots * 16));
        CHECK (loop.seq.loadTextRows (1, "D1|D1|D1|D1|D1|D1|D1|D1", 8));
        std::string phrase = "C1";
        for (int i = 1; i < slots; ++i)
            phrase += "|C1";
        CHECK (loop.seq.loadTextRows (1, phrase, slots));
        CHECK (loop.seq.getTrackLength() == slots * 16);
        for (int i = 0; i < 8; ++i)
            CHECK (loop.seq.getRawNote (i * 16) == (i < slots ? 36 : 38));
        CHECK (loop.seq.undo());
        for (int i = 0; i < 8; ++i)
            CHECK (loop.seq.getRawNote (i * 16) == 38);
    }
    Rig r;
    CHECK (! r.seq.loadTextRows (6, "C1|D1|E1|F1", 4));
    CHECK (! r.seq.loadTextRows (1, "C1|D1|E1", 4));
    CHECK (! r.seq.loadTextRows (1, "C1|D1|E1|bad", 4));
    CHECK (r.seq.loadTextRows (5, "C1|0|E1|F1", 4));
    CHECK (r.seq.getRawNote (64) == 36 && ! r.seq.stepOn (80)
           && r.seq.getRawNote (96) == 40 && r.seq.getRawNote (112) == 41);
    CHECK (r.seq.undo() && ! r.seq.undo());
    CHECK (r.seq.loadTextRow (1, "C1"));
    CHECK (r.seq.loadTextRow (2, "D1"));
    CHECK (r.seq.loadTextRow (3, "E1"));
    CHECK (r.seq.loadTextRow (4, "F1"));
    CHECK (r.seq.loadTextRow (8, "A1"));
    CHECK (! r.seq.loadTextRow (9, "A1"));
    CHECK (! r.seq.loadTextRow (4, "D1!!"));
    CHECK (r.seq.getTrackLength() == 64 && r.seq.getRawNote (0) == 36);
    CHECK (r.seq.getRawNote (16) == 38 && r.seq.getRawNote (32) == 40
           && r.seq.getRawNote (48) == 41 && ! r.seq.stepOn (63)
           && r.seq.getRawNote (112) == 45);
    r.seq.setSyncMode (AcidSequencer303::SyncMode::MidiClock);
    constexpr int kClock = 1000;
    for (int pulse = 0; pulse <= 384; ++pulse)
    {
        juce::MidiBuffer mb;
        if (pulse == 0) mb.addEvent (juce::MidiMessage::midiStart(), 0);
        if (pulse == 10) r.seq.stop();
        if (pulse == 50) r.seq.joinOnMidiBar();
        mb.addEvent (juce::MidiMessage::midiClock(), 0);
        r.seq.processBlock (mb, kClock, false, 0.0, 120.0);
        r.pos += kClock;
        if (pulse == 95) CHECK (! r.seq.isRunning());
    }
    const auto ons = r.ons();
    CHECK (ons.size() == 5);
    if (ons.size() == 5)
        for (int row = 0; row <= 4; ++row)
            CHECK (ons[row].at == row * 96 * kClock);
    CHECK (ons.size() < 2 || ons[1].note == 38);
}

static void testNumberedMidiSync()
{
    Rig r;
    r.seq.setTrackLength (64);
    for (int step = 0; step < 64; ++step)
        r.step (step, 36 + step);
    r.seq.setNumberedSync (true);

    constexpr int block = 137;
    constexpr int pulseSamples = 1000; // 120 BPM at 48 kHz
    const auto feed = [&] (int start, int beats, int firstBeat)
    {
        int pulse = 0;
        const auto jitter = [] (int p)
        {
            if (p % 24 == 0 && p != 0)
                return 160; // the beat marker and its F8 arrive over 3 ms late
            return p == 0 ? 0 : (p % 7 - 3) * 25;
        };
        while (r.pos < start + beats * 24000 + block)
        {
            juce::MidiBuffer midi;
            while (pulse < beats * 24)
            {
                const int at = start + pulse * pulseSamples + jitter (pulse);
                if (at >= r.pos + block)
                    break;
                CHECK (at >= r.pos);
                const auto offset = static_cast<int> (at - r.pos);
                if (pulse % 24 == 0)
                {
                    const auto beat = static_cast<uint8_t> ((firstBeat - 1 + pulse / 24) % 16 + 1);
                    const uint8_t marker[] {0xf0, 0x7d, 0x4d, 0x31, beat, 16, 0xf7};
                    midi.addEvent (marker, sizeof (marker), offset);
                }
                if (pulse != 58) // one missing Clock pulse while locked
                    midi.addEvent (juce::MidiMessage::midiClock(), offset);
                ++pulse;
            }
            r.seq.processBlock (midi, block, false, 0.0, 120.0);
            r.pos += block;
        }
    };

    feed (1000, 15, 5);
    CHECK (r.seq.isNumberedSyncLocked());
    const auto notes = r.ons();
    CHECK (notes.size() >= 56);
    for (std::size_t i = 0; i < 56 && i < notes.size(); ++i)
    {
        CHECK (notes[i].note == 36 + static_cast<int> ((20 + i) % 64));
        CHECK (std::abs (notes[i].at - (25000 + static_cast<long> (i) * 6000)) < 100);
    }

    r.run (50000);
    CHECK (! r.seq.isNumberedSyncLocked() && ! r.seq.isRunning());
    const auto beforeResume = r.ons().size();
    const auto restart = static_cast<int> (r.pos) + 1000;
    feed (restart, 3, 8);
    const auto resumed = r.ons();
    CHECK (r.seq.isNumberedSyncLocked() && resumed.size() > beforeResume);
    if (resumed.size() > beforeResume)
    {
        CHECK (resumed[beforeResume].note == 36 + 32);
        CHECK (std::abs (resumed[beforeResume].at - (restart + 24000)) < 100);
    }

    juce::MidiBuffer stop;
    stop.addEvent (juce::MidiMessage::midiStop(), 10);
    r.seq.processBlock (stop, block, false, 0.0, 120.0);
    CHECK (r.seq.getNumberedSync() && ! r.seq.isNumberedSyncLocked() && ! r.seq.isRunning());
    juce::MidiBuffer mark;
    const uint8_t one[] {0xf0, 0x7d, 0x4d, 0x31, 1, 16, 0xf7};
    mark.addEvent (juce::MidiMessage::midiStart(), 11);
    mark.addEvent (one, sizeof (one), 11);
    mark.addEvent (juce::MidiMessage::midiClock(), 11);
    for (int click = 0; click < 2; ++click)
    {
        const auto count = r.ons().size();
        r.seq.processBlock (mark, block, false, 0.0, 120.0);
        CHECK (r.seq.isNumberedSyncLocked() && r.seq.isRunning());
        CHECK (r.ons().size() == count + 1);
        CHECK (r.ons().back().note == 36 && r.ons().back().at == r.pos + 11);
        r.pos += block;
    }
}

static void testComputerNotes()
{
    constexpr char32_t layout[] = U"YXCVBNM,.-QWERTZUIOP\u00dc+";
    constexpr int notes[] { 0, 2, 4, 5, 7, 9, 11, 12, 14, 16,
                            12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31 };
    static_assert (SeqNoteKeys::keys.size() == std::size (notes));
    for (std::size_t i = 0; i < SeqNoteKeys::keys.size(); ++i)
    {
        CHECK (SeqNoteKeys::keys[i] == static_cast<int> (layout[i]));
        CHECK (SeqNoteKeys::offset (i) == notes[i]);
    }
    for (int n = 24; n <= 127; ++n)
    {
        const int next = SeqNoteKeys::cycle (n, 1);
        CHECK (SeqNoteKeys::cycle (next, -1) == n);
        CHECK (SeqNoteKeys::cycle (SeqNoteKeys::cycle (n, -1), 1) == n);
        CHECK (next % 12 == n % 12);
        CHECK (next == n + 12 || (n > 115 && next >= 24 && next < 36));
        CHECK (next <= 127);
    }
}

static void testBatchedFurnaceJoin()
{
    Rig r;
    r.seq.setTrackLength (64);
    for (int step = 0; step < 64; ++step)
        r.step (step, 36 + step);
    r.seq.setNumberedSync (true);

    // Join mid-song without Start. At 125 BPM Furnace sends 882-sample
    // pulses together at 1024-sample callback boundaries (44.1 -> 48 kHz).
    int p = 0;
    while (r.pos < 12 * 23040 - 256)
    {
        juce::MidiBuffer midi;
        while (true)
        {
            const int at = static_cast<int> (std::lround ((p * 882 / 1024) * 1024.0 * 48000 / 44100));
            if (at >= r.pos + 256) break;
            const int offset = static_cast<int> (at - r.pos);
            if (p % 24 == 0)
            {
                const uint8_t beat = static_cast<uint8_t> ((12 + p / 24) % 16 + 1);
                const uint8_t marker[] {0xf0, 0x7d, 0x4d, 0x31, beat, 16, 0xf7};
                midi.addEvent (marker, sizeof (marker), offset);
            }
            midi.addEvent (juce::MidiMessage::midiClock(), offset);
            ++p;
        }
        r.seq.processBlock (midi, 256, false, 0.0, 125.0);
        r.pos += 256;
        if (r.pos >= 24000)
            CHECK (r.seq.isNumberedSyncLocked() && r.seq.isRunning());
    }
    const auto notes = r.ons();
    CHECK (notes.size() >= 44);
    for (int i = 0; i < 44 && i < static_cast<int> (notes.size()); ++i)
    {
        CHECK (notes[i].note == 36 + (52 + i) % 64);
        CHECK (std::abs (notes[i].at - (23040L + i * 5760L)) < 1800);
    }
    r.run (16000);
    CHECK (! r.seq.isNumberedSyncLocked() && ! r.seq.isRunning());
}

static void testNumberedHoldover()
{
    Rig r;
    r.seq.setTrackLength (64);
    for (int step = 0; step < 64; ++step)
        r.step (step, 36 + step);
    r.seq.setNumberedSync (true);

    // 128 BPM at 48 kHz: two pulses per 1875 samples.
    for (int p = 0; p < 24 * 12; p += 2)
    {
        juce::MidiBuffer midi;
        if (p == 0)
            midi.addEvent (juce::MidiMessage::midiStart(), 0);
        const int beat = p / 24;
        if (p % 24 == 0 && (beat < 3 || beat > 5))
        {
            const uint8_t marker[] {0xf0, 0x7d, 0x4d, 0x31,
                static_cast<uint8_t> (beat + 1 + (beat >= 7 ? 1 : 0)), 16, 0xf7};
            midi.addEvent (marker, sizeof (marker), 0);
        }
        if (p < 30 || p >= 40)
        {
            midi.addEvent (juce::MidiMessage::midiClock(), 0);
            midi.addEvent (juce::MidiMessage::midiClock(), 938);
        }
        r.seq.processBlock (midi, 1875, false, 0.0, 128.0);
        r.pos += 1875;
        CHECK (r.seq.isNumberedSyncLocked() && r.seq.isRunning());
    }
    const auto notes = r.ons();
    CHECK (notes.size() >= 48);
    for (int i = 0; i < 48 && i < static_cast<int> (notes.size()); ++i)
    {
        CHECK (std::abs (notes[i].at - i * 5625L) < 60);
        CHECK (notes[i].note == 36 + i + (i >= 32 ? 4 : 0));
    }
    // Real clock loss must still silence the sequencer.
    r.run (15000);
    CHECK (! r.seq.isNumberedSyncLocked() && ! r.seq.isRunning());
}

static void testNumberedMarkerRecovery()
{
    Rig r;
    r.seq.setTrackLength (16);
    r.seq.setNumberedSync (true);
    for (int step = 0; step < 16; ++step)
        r.step (step, 36 + step);
    for (int p = 0; p < 240; ++p)
    {
        juce::MidiBuffer midi;
        if (p == 0)
            midi.addEvent (juce::MidiMessage::midiStart(), 0);
        // Beat 3 is a pulse late, then the original numbering resumes.
        if ((p % 24 == 0 && p != 48 && p <= 120) || p == 49)
        {
            const uint8_t marker[] {0xf0, 0x7d, 0x4d, 0x31,
                static_cast<uint8_t> (p / 24 + 1), 16, 0xf7};
            midi.addEvent (marker, sizeof (marker), 0);
        }
        midi.addEvent (juce::MidiMessage::midiClock(), 0);
        r.seq.processBlock (midi, 1000, false, 0.0, 120.0);
        r.pos += 1000;
        if (p < 216)
            CHECK (r.seq.isNumberedSyncLocked() && r.seq.isRunning());
    }
    CHECK (! r.seq.isNumberedSyncLocked() && ! r.seq.isRunning());
    const auto notes = r.ons();
    CHECK (notes.size() >= 36);
    for (int i = 0; i < 36 && i < static_cast<int> (notes.size()); ++i)
    {
        CHECK (notes[i].note == 36 + i % 16);
        CHECK (std::abs (notes[i].at - i * 6000L) <= 1000);
    }
}

static void testMidiBeatPllTempoChange()
{
    MidiBeatClock303 pll;
    for (int pulse = 0; pulse < 96; ++pulse)
        CHECK (pll.receive (pulse * 1000, 48000.0));
    for (int pulse = 96; pulse < 144; ++pulse)
        CHECK (pll.receive (95000 + (pulse - 95) * 900, 48000.0));
    CHECK (pll.pulse() == 143);
    CHECK (std::abs (pll.sampleAt (144) - (95000 + 49 * 900)) < 48);
}

static void testLoopLengthDoesNotDiscardSavedSlots()
{
    Rig r;
    r.seq.setTrackLength (32);
    CHECK (r.seq.loadTextRow (1, "C1"));
    CHECK (r.seq.loadTextRow (2, "D1"));
    CHECK (r.seq.loadTextRow (3, "E1"));
    CHECK (r.seq.loadTextRow (8, "F1"));
    CHECK (r.seq.getTrackLength() == 32);
    r.seq.start();
    r.run (40 * kStep);
    const auto ons = r.ons();
    CHECK (ons.size() == 3);
    if (ons.size() == 3)
        CHECK (ons[0].note == 36 && ons[1].note == 38 && ons[2].note == 36);
    CHECK (r.seq.getRawNote (32) == 40 && r.seq.getRawNote (112) == 41);
}

static void testTextPatternVoice()
{
    using PatternText303::Drive;
    using PatternText303::Waveform;
    const auto spaced = PatternText303::parse ("XC#4~! C C D - 0 0 0 0 - 0 0 0 0 - 0 0 0 0");
    const auto compact = PatternText303::parse ("XC#4!~CCD");
    CHECK (spaced && compact);
    if (! spaced || ! compact)
        return;
    for (std::size_t i = 0; i < spaced->size(); ++i)
    {
        CHECK ((*spaced)[i].note == (*compact)[i].note);
        CHECK ((*spaced)[i].voice.waveform == (*compact)[i].voice.waveform);
        CHECK ((*spaced)[i].voice.drive == (*compact)[i].voice.drive);
        CHECK ((*spaced)[i].accent == (*compact)[i].accent);
    }

    Rig r;
    CHECK (r.seq.loadTextPattern ("XC#4~! C YC - D5 D"));
    CHECK (! r.seq.stepOn (3)); // hyphen pads the group
    r.seq.start();
    r.run (6 * kStep);
    const auto ons = r.ons();
    CHECK (ons.size() == 5);
    if (ons.size() != 5)
        return;
    CHECK (ons[0].note == 73 && ons[0].vel == SEQ303_ACCENT_VELOCITY);
    CHECK (ons[0].voice.waveform == Waveform::Saw && ons[0].voice.drive == Drive::On);
    CHECK (ons[1].note == 72 && ons[1].vel == SEQ303_NOTE_VELOCITY);
    CHECK (ons[1].voice.waveform == Waveform::Saw && ons[1].voice.drive == Drive::Off);
    CHECK (ons[2].note == 72 && ons[2].voice.waveform == Waveform::Square);
    CHECK (ons[3].at - ons[0].at == 4 * kStep);
    CHECK (ons[3].note == 86 && ons[4].note == 86);
    CHECK (ons[4].voice.waveform == Waveform::Square && ons[4].voice.drive == Drive::Off);
    const auto plain = PatternText303::parse ("C#4");
    CHECK (plain && (*plain)[0].voice.waveform == Waveform::Panel && (*plain)[0].voice.drive == Drive::Panel);
}

static void testStepSpacingAndGate()
{
    Rig r;
    r.step (0, 40); r.step (1, 43); r.step (2, 45); r.step (3, 47);
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (4 * kStep * 2);

    const auto ons = r.ons();
    CHECK (ons.size() >= 8);
    CHECK (ons[0].note == 40 && ons[1].note == 43 && ons[2].note == 45 && ons[3].note == 47);
    CHECK (ons[4].note == 40);                       // pattern loops
    for (size_t i = 1; i < ons.size(); ++i)
        CHECK (ons[i].at - ons[i - 1].at == kStep);  // exactly one 16th apart

    // Plain note: gate is exactly 50% of a step (12 ticks)
    const long off = r.offAfter (40, ons[0].at);
    CHECK (off == ons[0].at + 12 * kTick);
    CHECK (off < ons[1].at);                         // released before the next note
}

static void testTextChain()
{
    Rig r;
    AcidSequencer303::TextChain chain {};
    for (const auto& [index, pattern] : {
             std::pair { 0, "XC3!" }, std::pair { 1, "YD3~" }, std::pair { 2, "XC3!" } })
        chain[static_cast<std::size_t> (index)] = *PatternText303::parse (pattern);
    CHECK (! r.seq.queueTextChain (chain, 0, 120.0f));
    CHECK (r.seq.queueTextChain (chain, 3, 120.0f));
    CHECK (! r.seq.isRunning()); // control thread does not start clocking
    r.run (16 * kStep * 4);
    const auto ons = r.ons();
    CHECK (ons.size() >= 4);
    if (ons.size() < 4)
        return;
    CHECK (ons[0].note == 60 && ons[1].note == 62 && ons[2].note == 60 && ons[3].note == 60);
    for (std::size_t i = 1; i < ons.size(); ++i)
        CHECK (ons[i].at - ons[i - 1].at == 16 * kStep);
    CHECK (ons[0].vel == SEQ303_ACCENT_VELOCITY);
    CHECK (ons[1].voice.waveform == PatternText303::Waveform::Square);
    CHECK (ons[1].voice.drive == PatternText303::Drive::On);

    CHECK (r.seq.loadTextPattern ("E3"));
    r.evs.clear();
    r.run (16 * kStep * 2);
    for (const auto& event : r.ons())
        CHECK (event.note == 64);
    r.seq.stop();
    CHECK (r.seq.queueTextChain (chain, 3, 125.25f));
    r.seq.cancelTextChain();
    r.run (512);
    CHECK (! r.seq.isRunning());
}

static void testAccentVelocity()
{
    Rig r;
    r.step (0, 40); r.step (1, 43, /*accent=*/true);
    r.seq.setTrackLength (2);
    r.seq.start();
    r.run (2 * kStep);
    const auto ons = r.ons();
    CHECK (ons[0].vel == SEQ303_NOTE_VELOCITY);
    CHECK (ons[1].vel == SEQ303_ACCENT_VELOCITY);
}

static void testSlideOverlapsNextNote()
{
    Rig r;
    r.step (0, 40, false, /*slide=*/true); r.step (1, 43);
    r.seq.setTrackLength (2);
    r.seq.start();
    r.run (2 * kStep);
    const auto ons = r.ons();
    const long off0 = r.offAfter (40, ons[0].at);
    CHECK (off0 > ons[1].at);                        // legato: still sounding when the next note starts
    CHECK (off0 < ons[1].at + kStep);                // but released within the next step
}

static void testMuteChokesGate()
{
    Rig r;
    r.step (0, 40, /*accent=*/true); r.step (1, 43);
    r.seq.setStepMute (0, true);
    r.seq.setTrackLength (2);
    r.seq.start();
    r.run (2 * kStep);
    const auto ons = r.ons();
    CHECK (! r.seq.accentOn (0));                    // mute clears accent
    CHECK (ons[0].mute && ! ons[1].mute);
    CHECK (ons[0].vel == SEQ303_NOTE_VELOCITY);
    CHECK (r.offAfter (40, ons[0].at) == ons[0].at + 6 * kTick);   // half the plain gate
}

static void testMuteKeepsSlideOverlap()
{
    Rig r;
    r.step (0, 40, false, /*slide=*/true); r.step (1, 43);
    r.seq.setStepMute (0, true);
    r.seq.setTrackLength (2);
    r.seq.start();
    r.run (2 * kStep);
    const auto ons = r.ons();
    CHECK (r.offAfter (40, ons[0].at) > ons[1].at);  // the slide extension is not choked
}

static void testHammerOverlapsAndFlagsNextNote()
{
    Rig r;
    r.step (0, 40, false, /*slide=*/true); r.step (1, 43); r.step (2, 45);
    r.seq.setHammer (0, true);
    r.seq.setTrackLength (3);
    r.seq.start();
    r.run (3 * kStep);
    const auto ons = r.ons();
    CHECK (! r.seq.slideOn (0));                     // hammer clears slide
    CHECK (r.offAfter (40, ons[0].at) > ons[1].at);  // legato like a slide
    CHECK (! ons[0].hammer && ons[1].hammer && ! ons[2].hammer);   // flag rides on the receiving note
    CHECK (r.offAfter (43, ons[1].at) < ons[2].at);  // the receiving step's own gate is plain
}

static void testHammerCarriesAcrossTie()
{
    Rig r;
    r.step (0, 40); r.step (2, 43);
    r.seq.setHammer (0, true);
    r.seq.setTie (1, true);
    r.seq.setTrackLength (3);
    r.seq.start();
    r.run (3 * kStep);
    const auto ons = r.ons();
    CHECK (ons.size() >= 2 && ons[1].note == 43 && ons[1].hammer);
    CHECK (r.offAfter (40, ons[0].at) > ons[1].at);
}

static void testRestIsSilent()
{
    Rig r;
    r.step (0, 40);                                   // steps 1..3 stay rests
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (8 * kStep);
    CHECK (r.ons().size() == 2);                     // one note per pass, none for the rests
}

static void testTieHoldsAcrossRest()
{
    Rig r;
    r.step (0, 40);
    r.seq.setTie (1, true);                          // rest + tie: step 0 keeps sounding
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (2 * kStep);
    const auto ons = r.ons();
    CHECK (ons.size() == 1);
    const long off = r.offAfter (40, ons[0].at);
    CHECK (off >= ons[0].at + kStep);                // gate spans into the tied step
}

static void testSameNoteSlideIsOneGate()
{
    Rig r;
    r.step (0, 40, false, /*slide=*/true); r.step (1, 40, /*accent=*/true);
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (2 * kStep);
    const auto ons = r.ons();
    CHECK (ons.size() == 2);
    CHECK (ons[1].vel == SEQ303_ACCENT_VELOCITY);    // the slid-into step keeps its accent

    int offs = 0;
    for (auto& e : r.evs) if (! e.on && e.note == 40) ++offs;
    CHECK (offs == 1);                               // one gate: step 0's release is dropped
    const long off = r.offAfter (40, ons[0].at);
    CHECK (off > ons[1].at + 10 * kTick);            // ...and step 1 owns the release
    CHECK (off <= ons[1].at + 12 * kTick);
}

static void testSlideCarriesAcrossTie()
{
    Rig r;
    r.step (0, 40, false, /*slide=*/true);
    r.seq.setTie (1, true);
    r.step (2, 43);
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (3 * kStep);
    const auto ons = r.ons();
    CHECK (ons.size() == 2 && ons[1].note == 43);
    const long off0 = r.offAfter (40, ons[0].at);
    CHECK (off0 > ons[1].at);                        // legato into the note after the tie
    CHECK (off0 < ons[1].at + kStep);
}

static void testPlayedStepDropsTie()
{
    AcidSequencer303 seq;
    seq.clearStepData (true);
    seq.setTie (3, true);
    seq.setRest (3, false);
    CHECK (! seq.tieOn (3));                         // as in aciduino: a played step is never tied
}

// CPU timing: events land on a free-running 1.8 ms interrupt grid, NoteOn
// ~1.0 ms and NoteOff ~2.35 ms after the interrupt (Schmidt, uPD650C-133).
static constexpr double kMs = 48.0;                  // samples per ms at 48 kHz

static void testCpuTimingDelaysGate()
{
    Rig plain, cpu;
    cpu.seq.setCpuTiming (true);
    for (Rig* r : { &plain, &cpu })
    {
        r->step (0, 40); r->step (1, 43); r->step (2, 45); r->step (3, 47);
        r->seq.setTrackLength (4);
        r->seq.start();
        r->run (8 * kStep + 1024);
    }

    CHECK (plain.evs.size() == cpu.evs.size());
    CHECK (plain.evs.size() >= 16);
    long firstOnDelay = -1;
    bool varies = false;
    for (size_t i = 0; i < plain.evs.size() && i < cpu.evs.size(); ++i)
    {
        const auto& p = plain.evs[i];
        const auto& c = cpu.evs[i];
        CHECK (p.on == c.on && p.note == c.note);    // same events, same order
        const long delay = c.at - p.at;
        if (c.on)
        {
            CHECK (delay >= 1.0 * kMs && delay <= 2.8 * kMs + 1);
            if (firstOnDelay < 0) firstOnDelay = delay;
            else if (delay != firstOnDelay) varies = true;
        }
        else
        {
            CHECK (delay >= 2.35 * kMs && delay <= 4.15 * kMs + 1);
        }
    }
    CHECK (varies);                                  // the grid beats against the tempo
}

static void testCpuTimingStopFlushesQueue()
{
    Rig r;
    r.seq.setCpuTiming (true);
    r.step (0, 40);
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (16, 16);                                  // NoteOn is queued, not yet due
    r.seq.stop();
    r.run (kStep);
    CHECK (r.ons().empty());                         // a queued NoteOn is dropped on stop
}

static std::vector<int> playedNotes (Rig& r)
{
    std::vector<int> n;
    for (auto& e : r.ons()) n.push_back (e.note);
    return n;
}

static void testPitchRotateKeepsRhythm()
{
    Rig plain, rot, back;
    for (Rig* r : { &plain, &rot, &back })
    {
        r->step (0, 40); r->step (2, 43, /*accent=*/true); r->step (3, 45);   // step 1 rests
        r->seq.setStepData (1, 50);
        r->seq.setTrackLength (4);
    }
    rot.seq.rotatePitches (1);
    back.seq.rotatePitches (-1);
    CHECK (rot.seq.getRawNote (0) == 43 && rot.seq.getRawNote (2) == 45 && rot.seq.getRawNote (3) == 40);
    CHECK (rot.seq.getRawNote (1) == 50);                // a rest keeps its stored pitch
    for (Rig* r : { &plain, &rot, &back })
    {
        r->seq.start();
        r->run (4 * kStep);
    }
    CHECK ((playedNotes (plain) == std::vector<int> { 40, 43, 45 }));
    CHECK ((playedNotes (rot)   == std::vector<int> { 43, 45, 40 }));
    CHECK ((playedNotes (back)  == std::vector<int> { 45, 40, 43 }));
    for (size_t i = 0; i < 3; ++i)
    {
        CHECK (rot.ons()[i].at == plain.ons()[i].at);    // rhythm unchanged
        CHECK (rot.ons()[i].vel == plain.ons()[i].vel);  // accent stays on its step
    }
}

static void testShiftRotatesPattern()
{
    Rig r;
    r.step (0, 40); r.step (1, 43, /*accent=*/true);
    r.step (5, 60);                                      // outside the length: untouched
    r.seq.setTrackLength (4);
    r.seq.shiftSteps (1);
    CHECK (r.seq.getRawNote (0) == 43 && r.seq.accentOn (0));
    CHECK (r.seq.getRawNote (3) == 40 && ! r.seq.accentOn (3));
    CHECK (r.seq.getRawNote (5) == 60);
    r.seq.start();
    r.run (4 * kStep);
    CHECK ((playedNotes (r) == std::vector<int> { 43, 40 }));   // starts on the old step 1
    CHECK (r.ons()[1].at - r.ons()[0].at == 3 * kStep);
    r.seq.shiftSteps (-1);
    CHECK (r.seq.getRawNote (0) == 40 && r.seq.getRawNote (1) == 43);
}

static void testShortestTurn()
{
    CHECK (AcidSequencer303::shortestTurn (-6, 7) == 1);    // menu wrap 6 -> 0 on 7 steps is one step on
    CHECK (AcidSequencer303::shortestTurn (6, 7) == -1);
    CHECK (AcidSequencer303::shortestTurn (3, 7) == 3);
    CHECK (AcidSequencer303::shortestTurn (-3, 7) == -3);
    CHECK (AcidSequencer303::shortestTurn (-15, 16) == 1);
    CHECK (AcidSequencer303::shortestTurn (8, 16) == 8);
    CHECK (AcidSequencer303::shortestTurn (5, 1) == 0);
}

static void testTransposeRewritesNotes()
{
    Rig r;
    r.step (0, 40); r.step (1, 43);
    r.seq.setStepData (2, 50);                       // a rest's stored pitch moves too
    CHECK (r.seq.transposeNotes (-5));
    CHECK (r.seq.getRawNote (0) == 35 && r.seq.getRawNote (1) == 38 && r.seq.getRawNote (2) == 45);
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (4 * kStep);
    CHECK ((playedNotes (r) == std::vector<int> { 35, 38 }));
}

static void testNumberedPreview()
{
    Rig r, phones;
    r.seq.setTrackLength (16);
    r.seq.setNumberedSync (true);
    for (int i = 0; i < 16; ++i)
    {
        r.step (i, 40 + i);
        r.step (16 + i, 80 + i);
    }
    for (int pulse = 0; pulse < 96; ++pulse)
    {
        juce::MidiBuffer midi;
        if (pulse % 24 == 0)
        {
            const uint8_t marker[] {0xf0, 0x7d, 0x4d, 0x31, static_cast<uint8_t> (pulse / 24 + 1), 16, 0xf7};
            midi.addEvent (marker, sizeof (marker), 0);
        }
        midi.addEvent (juce::MidiMessage::midiClock(), 0);
        phones.pos = r.pos;
        r.seq.processBlock (midi, 1000, false, 0.0, 120.0, false, true, &phones.seq, 1);
        r.pos += 1000;
    }
    const auto mainNotes = r.ons(), cueNotes = phones.ons();
    CHECK (mainNotes.size() >= 12 && mainNotes.size() == cueNotes.size());
    for (size_t i = 0; i < mainNotes.size(); ++i)
    {
        CHECK (mainNotes[i].at == cueNotes[i].at);
        CHECK (cueNotes[i].note == 80 + static_cast<int> (i % 16));
    }
}

static void testPatternHold()
{
    Rig r, phones;
    r.seq.setTrackLength (32);
    for (int i = 0; i < 32; ++i) r.step (i, 40 + i);
    for (int i = 0; i < 16; ++i) r.step (112 + i, 80 + i);
    r.seq.setSlide (112, true);
    r.seq.start();
    r.run (15 * kStep, kStep);
    r.seq.holdPattern (7);
    r.run (2 * kStep, kStep);
    CHECK (r.seq.getCurrentStep() == 113);
    CHECK (r.ons()[15].note == 80 && r.ons()[16].note == 81);
    CHECK (r.offAfter (80, 0) > r.ons()[16].at);
    r.seq.holdPattern (-1);
    r.run (kStep, kStep);
    CHECK (r.ons().back().note == 57 && r.seq.getCurrentStep() == 17);
    juce::MidiBuffer empty;
    for (int i = 18; i < 21; ++i)
    {
        phones.pos = r.pos;
        r.seq.processBlock (empty, kStep, false, 0.0, 120.0, false, true, &phones.seq, 7);
        r.pos += kStep;
        CHECK (r.seq.getCurrentStep() == i && phones.seq.getCurrentStep() == 112 + i - 18);
        CHECK (r.ons().back().at == phones.ons().back().at);
        CHECK (r.ons().back().note == 40 + i);
    }
    r.run (kStep, kStep);
    CHECK ((playedNotes (phones) == std::vector<int> { 80, 81, 82 }));
    CHECK (phones.offAfter (80, 0) > phones.ons()[1].at);
    phones.seq.resetPreview();
    r.seq.processBlock (empty, kStep, false, 0.0, 120.0, false, true, &phones.seq, 7);
    CHECK (phones.ons().back().note == 80);
    CHECK (r.ons().size() == 23 && r.ons().back().note == 62);
    CHECK (r.seq.getTrackLength() == 32);
    r.seq.holdPattern (7);
    r.seq.stop();
    r.seq.start();
    r.run (kStep, kStep);
    CHECK (r.ons().back().note == 40);
}

static void testLiveTranspose()
{
    Rig r;
    r.step (0, 40);
    r.step (1, 43, true, true);
    r.seq.setStepData (2, 127);
    r.step (16, 120);
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (kStep / 2);
    CHECK (r.seq.transposePatternSlot (0, 1, false));
    r.run (kStep);
    CHECK ((playedNotes (r) == std::vector<int> { 40, 44 }));
    CHECK (r.seq.accentOn (1) && r.seq.slideOn (1));
    CHECK (! r.seq.stepOn (2) && r.seq.getRawNote (2) == 127);
    CHECK (r.seq.getRawNote (16) == 120);
    CHECK (! r.seq.transposePatternSlot (0, 12, true));
    CHECK (r.seq.getRawNote (0) == 41);
    CHECK (r.seq.transposePatternSlot (1, -12, true));
    CHECK (r.seq.getRawNote (0) == 29 && r.seq.getRawNote (16) == 108);
    CHECK (r.seq.undo() && r.seq.getRawNote (16) == 120);
    CHECK (r.seq.undo() && r.seq.getRawNote (0) == 40);
}

static void testTransposeKeepsPatternInRange()
{
    Rig r;
    r.step (0, SEQ303_NOTE_MIN); r.step (1, 120);
    CHECK (r.seq.transposeNotes (-SEQ303_NOTE_MIN));  // below the GUI's C0 floor, down to MIDI 0
    CHECK (r.seq.getRawNote (0) == 0 && r.seq.getRawNote (1) == 120 - SEQ303_NOTE_MIN);
    CHECK (! r.seq.transposeNotes (-1));              // would pass MIDI 0
    r.seq.transposeNotes (SEQ303_NOTE_MIN);
    CHECK (! r.seq.transposeNotes (8));               // would pass MIDI 127
    CHECK (r.seq.getRawNote (0) == SEQ303_NOTE_MIN && r.seq.getRawNote (1) == 120);
}

// Swing, MPC style: the off-beat 16th lands at swing % of the 8th-note pair,
// so 75 % is 12 ticks late. Continuous, not limited to whole ticks.
static void testSwingDelaysOffbeats()
{
    Rig plain, swung;
    swung.seq.setSwingPercent (62.5f);              // 6 ticks
    for (Rig* r : { &plain, &swung })
    {
        r->step (0, 40); r->step (1, 43); r->step (2, 45); r->step (3, 47);
        r->seq.setTrackLength (4);
        r->seq.start();
        r->run (4 * kStep + 1024);
    }
    const auto p = plain.ons(), w = swung.ons();
    CHECK (p.size() == w.size() && w.size() >= 4);
    for (size_t i = 0; i < 4 && i < w.size(); ++i)
    {
        const long late = (i % 2) ? 6 * kTick : 0;
        CHECK (w[i].at - p[i].at == late);           // only off-beats move
        CHECK (w[i].note == p[i].note);
        const long gate = swung.offAfter (w[i].note, w[i].at) - w[i].at;
        CHECK (gate == 12 * kTick);                  // plain notes keep their 12 ticks
    }
}

static void testSwingIsContinuous()
{
    Rig r;
    r.seq.setSwingPercent (60.0f);                   // 4.8 ticks = 1200 samples
    r.step (0, 40); r.step (1, 43);
    r.seq.setTrackLength (2);
    r.seq.start();
    r.run (2 * kStep - 512);
    const auto ons = r.ons();
    CHECK (ons.size() == 2);
    if (ons.size() == 2)
    {
        CHECK (ons[1].at - ons[0].at == kStep + 1200);
        CHECK (r.offAfter (43, ons[1].at) - ons[1].at == 12 * kTick);
    }
}

static void testSwingKeepsSlideLegato()
{
    for (float pct : { 66.0f, 75.0f })
        for (int from : { 0, 1 })                    // slide out of an on-beat and out of an off-beat
        {
            Rig r;
            r.seq.setSwingPercent (pct);
            r.step (from, 40, false, /*slide=*/true); r.step (from + 1, 43);
            r.seq.setTrackLength (4);
            r.seq.start();
            r.run (4 * kStep);
            const auto ons = r.ons();
            CHECK (ons.size() == 2);
            if (ons.size() != 2) continue;
            const long off40 = r.offAfter (40, ons[0].at);
            CHECK (off40 - ons[1].at == 8 * kTick);  // same 8-tick overhang as unswung
            CHECK (off40 < r.offAfter (43, ons[1].at));   // no glide back to the slide source
        }
}

static void testSwingTieEndsInItsStep()
{
    Rig r;
    r.seq.setSwingPercent (62.5f);
    r.step (0, 40);
    r.seq.setTie (1, true);                          // tie lands on the late off-beat
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (2 * kStep);
    const auto ons = r.ons();
    CHECK (ons.size() == 1);
    CHECK (r.offAfter (40, ons[0].at) - ons[0].at == (36 + 6) * kTick);   // half way through the late tie step
}

// At 75 % an off-beat gate ends on the next onset; CPU Timing's longer NoteOff
// latency must not push the release past the next NoteOn.
static void testSwingReleasesBeforeNextNoteWithCpuTiming()
{
    for (bool tie : { false, true })
    {
        Rig r;
        r.seq.setSwingPercent (75.0f);
        r.seq.setCpuTiming (true);
        r.step (0, 40); r.step (1, 40); r.step (2, 40); r.step (3, 40);
        if (tie) { r.seq.setRest (1, true); r.seq.setTie (1, true); }
        r.seq.setTrackLength (4);
        r.seq.start();
        r.run (8 * kStep);
        const auto ons = r.ons();
        CHECK (ons.size() >= (tie ? 5u : 7u));
        for (size_t i = 1; i < ons.size(); ++i)
        {
            const long off = r.offAfter (40, ons[i - 1].at);
            CHECK (off != -1 && off <= ons[i].at);
        }
    }
}

static void testSwingHostStartMidPair()
{
    Rig r;
    r.seq.setSyncMode (AcidSequencer303::SyncMode::Host);
    r.seq.setSwingPercent (75.0f);
    r.step (0, 40); r.step (1, 43);
    r.seq.setTrackLength (2);
    r.seq.start();
    juce::MidiBuffer empty;
    double ppq = 0.25;                               // starts on the off-beat step
    for (int b = 0; b < 8; ++b)
    {
        r.seq.processBlock (empty, 512, true, ppq, 120.0);
        r.pos += 512;
        ppq += 512.0 / 24000.0;
    }
    const auto ons = r.ons();
    CHECK (! ons.empty());
    if (! ons.empty())
        CHECK (ons[0].note == 43 && ons[0].at == 12 * kTick);
}

static void testSwingMidiClockNotQuantised()
{
    Rig r;
    r.seq.setSyncMode (AcidSequencer303::SyncMode::MidiClock);
    r.seq.setSwingPercent (54.0f);                   // 1.92 ticks = 480 samples
    r.step (0, 40); r.step (1, 43);
    r.seq.setTrackLength (2);
    constexpr int kClock = 1000;                     // 24 PPQN at 120 bpm, 48 kHz
    for (int b = 0; b < 2 * 6 + 2; ++b)
    {
        juce::MidiBuffer mb;
        if (b == 0) mb.addEvent (juce::MidiMessage::midiStart(), 0);
        mb.addEvent (juce::MidiMessage::midiClock(), 0);
        r.seq.processBlock (mb, kClock, false, 0.0, 120.0);
        r.pos += kClock;
    }
    const auto ons = r.ons();
    CHECK (ons.size() >= 2);
    if (ons.size() >= 2)
        CHECK (ons[1].at - ons[0].at == kStep + 480);
}

// Hosts that implement transport looping as stop + restart (Cubase, Ardour)
// drop isPlaying for a buffer at the right locator.  The wrap must not tear
// the sequencer down: it stays running through the gap and the pattern
// continues from the loop point.
static void testHostLoopWrapKeepsSequencerRunning()
{
    Rig r;
    r.seq.setSyncMode (AcidSequencer303::SyncMode::Host);
    r.seq.setTrackLength (2);
    r.step (0, 40); r.step (1, 43);
    r.seq.start();
    juce::MidiBuffer empty;
    auto onsCount = [&r]
    {
        size_t n = 0;
        for (const auto& e : r.evs) if (e.on) ++n;
        return n;
    };

    r.seq.processBlock (empty, 512, true, 0.0, 120.0);          // playing, top of the loop
    r.pos += 512;
    CHECK (r.seq.isRunning());
    CHECK (onsCount() >= 1);                                  // step 0 played
    const size_t onsBefore = onsCount();

    r.seq.processBlock (empty, 512, false, 0.0, 120.0, true);   // pause at the loop start = wrap
    r.pos += 512;
    CHECK (r.seq.isRunning());                                // survive the loop-wrap stop

    r.seq.processBlock (empty, 512, true, 0.0, 120.0, true);    // play resumes at the loop point
    r.pos += 512;
    CHECK (r.seq.isRunning());
    CHECK (onsCount() > onsBefore);                            // continue after the wrap
}

// A genuine transport stop still stops the sequencer: hostLoopWrap is true only
// when the caller (JC303::renderMidi) judged the stop a loop-wrap rewind.
static void testHostRealStopStopsSequencer()
{
    Rig r;
    r.seq.setSyncMode (AcidSequencer303::SyncMode::Host);
    r.step (0, 40);
    r.seq.start();
    juce::MidiBuffer empty;

    r.seq.processBlock (empty, 512, true, 12.0, 120.0);         // playing mid-project
    r.pos += 512;
    CHECK (r.seq.isRunning());

    r.seq.processBlock (empty, 512, false, 12.0, 120.0);        // a real stop
    r.pos += 512;
    CHECK (! r.seq.isRunning());
}

// JUCE's LV2 wrapper never supplies ppqPosition. Host sync must still play the
// whole pattern: the sequencer falls back to its own clock at the host tempo.
static void testHostClockWithoutPpqKeepsPlaying()
{
    Rig r;
    r.seq.setSyncMode (AcidSequencer303::SyncMode::Host);
    r.step (0, 40); r.step (1, 43); r.step (2, 45); r.step (3, 47);
    r.seq.setTrackLength (4);
    r.seq.start();
    juce::MidiBuffer empty;

    for (int b = 0; b < 200; ++b)
    {
        r.seq.processBlock (empty, 512, true, 0.0, 120.0, false, /*hostPpqValid=*/false);
        r.pos += 512;
    }

    const auto ons = r.ons();
    CHECK (ons.size() >= 8);
    bool movedOn = false;
    for (size_t i = 4; i < ons.size(); ++i)
        if (ons[i].note != ons[0].note) movedOn = true;
    CHECK (movedOn);                                 // step 0 is not replayed forever
    CHECK (r.seq.getClockAlive());
}

// A host that reports a ppq which does not move is not usable either: replaying
// tick 0 every buffer would repeat step 0. Treat it like a missing position.
static void testHostStalledPpqFallsBackToInternalClock()
{
    Rig r;
    r.seq.setSyncMode (AcidSequencer303::SyncMode::Host);
    r.step (0, 40); r.step (1, 43); r.step (2, 45); r.step (3, 47);
    r.seq.setTrackLength (4);
    r.seq.start();
    juce::MidiBuffer empty;

    for (int b = 0; b < 200; ++b)
    {
        r.seq.processBlock (empty, 512, true, 0.0, 120.0, false, /*hostPpqValid=*/true);
        r.pos += 512;
    }

    const auto ons = r.ons();
    CHECK (ons.size() >= 8);
    bool movedOn = false;
    for (size_t i = 4; i < ons.size(); ++i)
        if (ons[i].note != ons[0].note) movedOn = true;
    CHECK (movedOn);
}

// The host tempo must not overwrite the internal tempo: switching back to
// Internal has to keep the Seq Tempo knob's value.
static void testHostTempoDoesNotOverwriteInternalTempo()
{
    Rig r;
    r.seq.setTempo (100.0f);
    r.seq.setSyncMode (AcidSequencer303::SyncMode::Host);
    r.step (0, 40);
    r.seq.start();
    juce::MidiBuffer empty;
    for (int b = 0; b < 8; ++b)
        r.seq.processBlock (empty, 512, true, 1.0, 140.0);

    CHECK (r.seq.getTempo() == 100.0f);

    r.seq.setSyncMode (AcidSequencer303::SyncMode::Internal);
    r.seq.processBlock (empty, 512, false, 0.0, 120.0);
    CHECK (r.seq.getTempo() == 100.0f);
}

// ---- re-roll ----------------------------------------------------------------

static void testRerollPitchesKeepsRhythm()
{
    AcidSequencer303 seq;
    for (int run = 0; run < 20; ++run)
    {
        seq.acidRandomize (60, 50, 50, 50, 0, 36, 12);
        bool rest[SEQ303_STEP_MAX], tie[SEQ303_STEP_MAX], acc[SEQ303_STEP_MAX], sld[SEQ303_STEP_MAX];
        for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        {
            rest[i] = ! seq.stepOn (i); tie[i] = seq.tieOn (i);
            acc[i] = seq.accentOn (i);  sld[i] = seq.slideOn (i);
        }
        seq.randomizePitches (0, 60, 12);            // a range the old notes cannot be in
        for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        {
            CHECK (rest[i] == ! seq.stepOn (i) && tie[i] == seq.tieOn (i));
            CHECK (acc[i] == seq.accentOn (i) && sld[i] == seq.slideOn (i));
            if (seq.stepOn (i))
                CHECK (seq.getRawNote (i) >= 60 && seq.getRawNote (i) < 72);
        }
    }
}

static void testRerollRhythmKeepsPitchOrder()
{
    const int pitches[] = { 40, 43, 45, 47 };
    for (int run = 0; run < 20; ++run)
    {
        AcidSequencer303 seq;
        seq.clearStepData (true);
        const int at[] = { 0, 2, 5, 9 };
        for (int k = 0; k < 4; ++k) { seq.setStepData (at[k], (uint8_t) pitches[k]); seq.setRest (at[k], false); }
        seq.setTrackLength (12);

        seq.randomizeRhythm (run < 10 ? 50 : 100, 50, 50, 50);
        int k = 0;
        for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        {
            if (! seq.stepOn (i)) continue;
            CHECK (seq.getRawNote (i) == pitches[k % 4]);   // same pitches, same order, wrapping
            ++k;
        }
        if (run >= 10) CHECK (k == SEQ303_STEP_MAX);       // fill 100: every step plays
    }
}

// ---- pitch length (polymeter) ------------------------------------------------

static void setSevenNotes (Rig& r)                   // 7 note steps in 8, pitches 40..46, step 3 rests
{
    const int at[] = { 0, 1, 2, 4, 5, 6, 7 };
    for (int k = 0; k < 7; ++k) r.step (at[k], 40 + k);
    r.seq.setTrackLength (8);
}

static void testPitchLengthCyclesAcrossBars()
{
    Rig r;
    setSevenNotes (r);
    r.seq.setPitchLength (5);
    r.seq.start();
    r.run (3 * 8 * kStep);
    const auto n = playedNotes (r);
    CHECK (n.size() >= 21);
    for (size_t i = 0; i < 21 && i < n.size(); ++i)
        CHECK (n[i] == 40 + static_cast<int> (i % 5));   // 5-pitch loop over 7 note steps, carried across bars
}

static void testPitchLengthOffAndRotate()
{
    Rig off, rot;
    for (Rig* r : { &off, &rot }) setSevenNotes (*r);
    rot.seq.rotatePitches (2);                         // rewrites all 7 pitches, then loops the first 5
    rot.seq.setPitchLength (5);
    for (Rig* r : { &off, &rot }) { r->seq.start(); r->run (2 * 8 * kStep); }
    const auto a = playedNotes (off), b = playedNotes (rot);
    for (size_t i = 0; i < 14 && i < a.size(); ++i)
        CHECK (a[i] == 40 + static_cast<int> (i % 7));  // off: each step plays its own pitch
    for (size_t i = 0; i < 14 && i < b.size(); ++i)
        CHECK (b[i] == 42 + static_cast<int> (i % 5));
}

static void testPitchLengthFollowsHostPosition()
{
    Rig r;
    setSevenNotes (r);
    r.seq.setPitchLength (5);
    r.seq.setSyncMode (AcidSequencer303::SyncMode::Host);
    juce::MidiBuffer empty;
    r.seq.processBlock (empty, 512, true, 0.0, 120.0);   // enter Host mode while playing
    r.evs.clear();
    // jump to bar 3 (8-step pattern = 2 quarters; step 24 = start of the 4th loop)
    const double ppq = 24.0 / 4.0;
    r.seq.processBlock (empty, 512, true, ppq, 120.0);
    const auto n = playedNotes (r);
    CHECK (n.size() >= 1);
    if (! n.empty())
        CHECK (n[0] == 40 + (3 * 7) % 5);            // 3 loops x 7 notes = note index 21
}

// ---- undo -----------------------------------------------------------------------

static std::vector<int> stepSignature (const AcidSequencer303& seq)
{
    std::vector<int> v;
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        v.push_back (seq.getRawNote (i) * 16 + seq.stepOn (i) * 8 + seq.tieOn (i) * 4
                     + seq.accentOn (i) * 2 + seq.slideOn (i));
    return v;
}

static void testUndoRedoPattern()
{
    AcidSequencer303 seq;
    CHECK (! seq.canUndo() && ! seq.canRedo());
    seq.acidRandomize (60, 50, 50, 50, 0, 36, 24);
    const auto a = stepSignature (seq);

    seq.pushUndo();
    seq.acidRandomize (60, 50, 50, 50, 0, 36, 24);
    const auto b = stepSignature (seq);
    CHECK (a != b);

    seq.pushUndo();
    seq.randomizePitches (0, 60, 12);
    const auto c = stepSignature (seq);

    CHECK (seq.undoCount() == 2 && seq.canUndo());
    CHECK (seq.undo() && stepSignature (seq) == b);
    CHECK (seq.undo() && stepSignature (seq) == a);
    CHECK (! seq.undo() && stepSignature (seq) == a);  // nothing left
    CHECK (seq.redoCount() == 2);
    CHECK (seq.redo() && stepSignature (seq) == b);
    CHECK (seq.redo() && stepSignature (seq) == c);
    CHECK (! seq.redo());

    seq.undo();
    seq.pushUndo();                                    // a new edit clears redo
    CHECK (! seq.canRedo());
}

static void testUndoHistoryIsBounded()
{
    AcidSequencer303 seq;
    for (int i = 0; i < 40; ++i)
    {
        seq.pushUndo();
        seq.acidRandomize (60, 50, 50, 50, 0, 36, 24);
    }
    CHECK (seq.undoCount() == AcidSequencer303::kUndoDepth);
    int n = 0;
    while (seq.undo()) ++n;
    CHECK (n == AcidSequencer303::kUndoDepth);
}

static void testPitchPlayhead()
{
    Rig r;
    setSevenNotes (r);                               // note steps 0,1,2,4,5,6,7
    r.seq.setPitchLength (5);
    CHECK (r.seq.getPitchPlayhead() == -1);          // stopped
    r.seq.start();
    r.run (12 * kStep + kStep / 2);                  // second pass, step 4 = 4th note
    CHECK (r.seq.getCurrentStep() == 4);
    CHECK (r.seq.getPitchPlayhead() == 0);           // note index 7 + 3 = 10 -> pitch entry 0 -> step 0

    r.run (kStep);                                   // step 5 = 5th note: index 11 -> entry 1 -> step 1
    CHECK (r.seq.getPitchPlayhead() == 1);

    r.seq.setPitchLength (0);
    r.run (kStep);                                   // off: pitch playhead follows the step
    CHECK (r.seq.getPitchPlayhead() == r.seq.getCurrentStep());

    r.seq.stop();
    CHECK (r.seq.getPitchPlayhead() == -1);
}

static void testStopReleasesNote()
{
    Rig r;
    r.step (0, 40, false, true);                     // slide: note is still held mid-step
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (kTick * 6);
    CHECK (r.ons().size() == 1);
    CHECK (r.offAfter (40, 0) == -1);                // still sounding
    r.seq.stop();
    CHECK (r.offAfter (40, 0) != -1);                // stop sent the note-off
    CHECK (! r.seq.isRunning());
}

static void testTempoClamp()
{
    AcidSequencer303 seq;
    seq.setTempo (5.0f);   CHECK (seq.getTempo() == 20.0f);
    seq.setTempo (999.0f); CHECK (seq.getTempo() == 300.0f);
    seq.setTempo (133.0f); CHECK (seq.getTempo() == 133.0f);
}

// ---- acidRandomize ----------------------------------------------------------

static void testRandomizeFillAndFlags()
{
    AcidSequencer303 seq;
    seq.acidRandomize (100, 0, 0, 0, 0, 36, 24);
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        CHECK (seq.stepOn (i));
        CHECK (! seq.accentOn (i) && ! seq.slideOn (i) && ! seq.tieOn (i));
        CHECK (seq.getRawNote (i) >= 36 && seq.getRawNote (i) < 60);
    }

    seq.acidRandomize (0, 100, 100, 100, 0, 36, 24);
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        CHECK (! seq.stepOn (i));                    // fill 0: every step is a rest

    seq.acidRandomize (100, 100, 100, 100, 0, 36, 24);
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        CHECK (seq.accentOn (i) && seq.slideOn (i) && ! seq.tieOn (i)); // tie only lands on rests
}

static void testRandomizeTieRule()
{
    AcidSequencer303 seq;
    for (int run = 0; run < 100; ++run)
    {
        seq.acidRandomize (50, 0, 0, 100, 0, 36, 24);
        for (int i = 0; i < SEQ303_STEP_MAX; ++i)
        {
            if (! seq.tieOn (i))
                continue;
            const int prev = (i == 0) ? SEQ303_STEP_MAX - 1 : i - 1;
            CHECK (! seq.stepOn (i));                              // ties live on rests
            CHECK (seq.stepOn (prev) || seq.tieOn (prev));         // ...that follow a note or tie
        }
    }
}

static void testRandomizeSilencesHeldNote()
{
    Rig r;
    r.step (0, 40, false, true);
    r.seq.setTrackLength (4);
    r.seq.start();
    r.run (kTick * 6);
    const int before = r.allNotesOffCalls;
    r.seq.acidRandomize (100, 0, 0, 0, 0, 36, 24);
    CHECK (r.allNotesOffCalls > before);             // host gets told to reset held-note state
    CHECK (r.offAfter (40, 0) != -1);
}

static void testReversePlaybackRunsBackwards()
{
    Rig r;
    r.step (0, 40); r.step (1, 43); r.step (2, 45); r.step (3, 47);
    r.seq.setReverse (2, true);
    r.seq.setTrackLength (4);
    r.seq.setReversePlayback (true);
    r.seq.start();
    r.run (4 * kStep);

    const auto ons = r.ons();
    CHECK (ons.size() >= 4);
    CHECK (ons[0].note == 47 && ons[1].note == 45 && ons[2].note == 43 && ons[3].note == 40);
    CHECK (ons[0].reverse && ! ons[1].reverse);     // a reverse-flagged step plays forward in reverse
}

static void testReversePlaybackStartsTiedRunAtFarEnd()
{
    Rig r;
    r.step (0, 40);
    r.seq.setTie (1, true); r.seq.setTie (2, true);  // step 0 holds through steps 1-2
    r.step (3, 47);
    r.seq.setTrackLength (4);
    r.seq.setReversePlayback (true);
    r.seq.start();
    r.run (4 * kStep);

    const auto ons = r.ons();
    CHECK (ons.size() == 2);
    CHECK (ons[0].note == 47 && ons[1].note == 40);
    CHECK (ons[1].at - ons[0].at == kStep);          // the run starts on its last tied rest
    CHECK (r.offAfter (40, ons[1].at) == ons[1].at + 2 * kStep + 12 * kTick);
}

static void testReversePlaybackSlidesIntoTiedNote()
{
    // forward: 40 slides into 43, which holds through tied step 2. Reverse: the run starts at
    // step 2 (43) and slides into 40, the flag on its forward sender
    Rig r;
    r.step (0, 40, false, /*slide=*/true); r.step (1, 43);
    r.seq.setTie (2, true);
    r.seq.setTrackLength (3);
    r.seq.setReversePlayback (true);
    r.seq.start();
    r.run (3 * kStep);

    const auto ons = r.ons();
    CHECK (ons.size() >= 2 && ons[0].note == 43 && ons[1].note == 40);
    CHECK (ons[1].at - ons[0].at == 2 * kStep);
    CHECK (r.offAfter (43, ons[0].at) > ons[1].at);   // legato: 40 starts before 43 ends
}

static void testReversePlaybackSlidesOutOfTiedNote()
{
    // forward: 40 holds through tied step 1 and slides into 47. Reverse: 47 slides into 40's run,
    // the flag on the run's anchor
    Rig r;
    r.step (0, 40, false, /*slide=*/true);
    r.seq.setTie (1, true);
    r.step (2, 47);
    r.seq.setTrackLength (3);
    r.seq.setReversePlayback (true);
    r.seq.start();
    r.run (3 * kStep);

    const auto ons = r.ons();
    CHECK (ons.size() >= 2 && ons[0].note == 47 && ons[1].note == 40);
    CHECK (ons[1].at - ons[0].at == kStep);
    CHECK (r.offAfter (47, ons[0].at) > ons[1].at);   // legato: 40 starts before 47 ends
}

static void testHammerIntoFlagsTheReceivingNote()
{
    Rig r;
    r.step (0, 40); r.seq.setHammer (0, true); r.step (1, 43);
    r.seq.setTrackLength (2);
    r.seq.start();
    r.run (2 * kStep);

    const auto ons = r.ons();
    CHECK (! ons[0].hammer && ons[1].hammer);
    CHECK (r.offAfter (40, ons[0].at) > ons[1].at);  // hammer overlaps like a slide
}

static void testTiedReversedNoteCarriesGateAndMirrorsIndicator()
{
    Rig r;
    r.step (0, 40); r.seq.setReverse (0, true);
    r.seq.setTie (1, true); r.seq.setTie (2, true);
    r.step (3, 47);
    r.seq.setTrackLength (4);
    r.seq.start();

    r.run (kStep / 2);
    const auto ons = r.ons();
    CHECK (ons.size() == 1 && ons[0].reverse);
    CHECK (ons[0].gate == (2 * 24 + 12) * kTick);   // the whole tied section
    CHECK (r.seq.getCurrentStep() == 2);            // indicator starts at the section's end
    r.run (kStep);
    CHECK (r.seq.getCurrentStep() == 1);
    r.run (kStep);
    CHECK (r.seq.getCurrentStep() == 0);
    r.run (kStep);
    CHECK (r.seq.getCurrentStep() == 3);            // back to normal after the section
}

static void testFlaggedTiedSectionMirrorsIndicatorInReverse()
{
    Rig r;
    r.step (0, 40); r.seq.setReverse (0, true);
    r.seq.setTie (1, true); r.seq.setTie (2, true);
    r.step (3, 47);
    r.seq.setTrackLength (4);
    r.seq.setReversePlayback (true);
    r.seq.start();

    r.run (kStep / 2);
    CHECK (r.seq.getCurrentStep() == 3);
    r.run (kStep);                                   // the run's far end triggers the anchor note
    CHECK (r.ons().size() == 2 && ! r.ons()[1].reverse);
    CHECK (r.seq.getCurrentStep() == 0);            // reverse of reverse: starts at the note
    r.run (kStep);
    CHECK (r.seq.getCurrentStep() == 1);
    r.run (kStep);
    CHECK (r.seq.getCurrentStep() == 2);
}

static void testMidiInputStatus()
{
    MidiInputStatus303 status;
    std::uint8_t marker[] = {0xf0, 0x7d, 0x4d, 0x31, 1, 16, 0xf7};
    for (int cycle : {16, 32})
    {
        marker[5] = static_cast<std::uint8_t> (cycle);
        for (int beat = 1; beat <= cycle + 1; ++beat)
        {
            marker[4] = static_cast<std::uint8_t> (beat > cycle ? 1 : beat);
            status.receiveMarker (marker, 7);
            for (int tick = 0; tick < 24; ++tick)
            {
                const int ms = (beat * 24 + tick) * 20;
                status.receive (MidiInputStatus303::clockByte, ms);
                CHECK (status.lights(ms).beat == marker[4] && status.lights(ms).cycle == cycle);
                CHECK (std::abs (status.beatsUntilOne (ms) - (cycle + 1 - marker[4] - tick / 24.0)) < 1e-8);
            }
        }
        const int next = (cycle + 2) * 24 * 20;
        marker[4] = 0;
        status.receiveMarker (marker, 7);
        status.receive (MidiInputStatus303::clockByte, next);
        CHECK (status.lights(next).beat == 0);
        marker[4] = 2;
        status.receiveMarker (marker, 7);
        status.receive (MidiInputStatus303::clockByte, next + 20);
        CHECK (status.lights(next + 1020).beat == 0);
        CHECK (status.beatsUntilOne (next + 1020) == 0);
        status.receive (MidiInputStatus303::stopByte, next + 40);
        CHECK (status.lights(next + 40).beat == 0);
        status.reset();
    }
    for (int tick = 0; tick <= 24; ++tick)
        status.clockSample (tick * 1000 + (tick % 2) * 25, 48000);
    CHECK (status.tempo() == 120.f);
    for (int tick = 1; tick <= 24; ++tick)
        status.clockSample (24000 + tick * 800, 48000);
    CHECK (status.tempo() == 150.f);
    status.clockSample (96000, 48000);
    CHECK (status.tempo() == 0.f);
    status.reset();
    CHECK (! status.lights(0).clock && ! status.lights(0).start && ! status.lights(0).downbeat);
    for (int tick = 0; tick < 100; ++tick)
        status.receive (MidiInputStatus303::clockByte, tick * 20);
    CHECK (status.lights(1980).clock && ! status.lights(1980).downbeat);

    status.receive (MidiInputStatus303::startByte, 2000);
    CHECK (status.lights(2000).start && status.lights(2000).downbeat);
    for (int tick = 0; tick < 96; ++tick)
        status.receive (MidiInputStatus303::clockByte, 2000 + tick * 20);
    CHECK (status.lights(3900).clock && ! status.lights(3900).downbeat);
    status.receive (MidiInputStatus303::clockByte, 3920);
    CHECK (! status.lights(3920).start && status.lights(3920).downbeat);

    status.receive (MidiInputStatus303::stopByte, 3930);
    for (int tick = 0; tick < 96; ++tick)
        status.receive (MidiInputStatus303::clockByte, 3940 + tick * 20);
    CHECK (status.lights(5840).clock && ! status.lights(5840).downbeat);
    CHECK (! status.lights(6840).clock);

    status.receive (MidiInputStatus303::startByte, 7000);
    for (int tick = 0; tick < 97; ++tick)
        status.receive (MidiInputStatus303::clockByte, 8200 + tick * 20);
    CHECK (status.lights(10120).clock && ! status.lights(10120).downbeat);
    status.reset();
    CHECK (! status.lights(10120).clock);
}

static void testPatternBank()
{
    AcidSequencer303 source, target;
    TrackData303 data;
    data.stepLength = 16;
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        data.step[i].note = static_cast<uint8_t> (i);
        data.step[i].rest = (i % 5 == 0);
        data.step[i].accent = (i % 2 == 1);
        data.step[i].slide = (i % 4 >= 2);
    }
    data.step[127].voice.drive = PatternText303::Drive::On;
    source.loadTrackData (data);
    const auto bank = PatternBank303::encode (source);
    const auto original = PatternBank303::encode (target);
    const auto length = target.getTrackLength();
    CHECK (PatternBank303::load (target, bank));
    CHECK (target.getTrackLength() == length);
    CHECK (PatternBank303::encode (target) == bank);
    for (int i = 0; i < SEQ303_STEP_MAX; ++i)
    {
        const auto& step = target.getTrackData().step[i];
        CHECK (step.note == i && step.rest == data.step[i].rest);
        CHECK (step.accent == data.step[i].accent && step.slide == data.step[i].slide);
    }
    CHECK (target.undo());
    CHECK (PatternBank303::encode (target) == original);
    auto bad = bank;
    bad[bad.getSize() - 1] = 9;
    CHECK (!PatternBank303::load (target, bad));
    bad.setSize (bad.getSize() - 1);
    CHECK (!PatternBank303::load (target, bad));
    CHECK (PatternBank303::encode (target) == original);
    CHECK (target.redo());
    CHECK (PatternBank303::encode (target) == bank);
}

int main()
{
    testPatternBank();
    testMidiInputStatus();
    testQuantizedImport();
    testTextPattern();
    testCopyStepField();
    testClearPatternSlot();
    testPatternRowsAndMidiBarJoin();
    testNumberedMidiSync();
    testNumberedHoldover();
    testBatchedFurnaceJoin();
    testComputerNotes();
    testNumberedMarkerRecovery();
    testMidiBeatPllTempoChange();
    testLoopLengthDoesNotDiscardSavedSlots();
    testTextPatternVoice();
    testTextChain();
    testStepSpacingAndGate();
    testReversePlaybackRunsBackwards();
    testReversePlaybackStartsTiedRunAtFarEnd();
    testReversePlaybackSlidesIntoTiedNote();
    testReversePlaybackSlidesOutOfTiedNote();
    testHammerIntoFlagsTheReceivingNote();
    testTiedReversedNoteCarriesGateAndMirrorsIndicator();
    testFlaggedTiedSectionMirrorsIndicatorInReverse();
    testAccentVelocity();
    testSlideOverlapsNextNote();
    testMuteChokesGate();
    testMuteKeepsSlideOverlap();
    testHammerOverlapsAndFlagsNextNote();
    testHammerCarriesAcrossTie();
    testRestIsSilent();
    testTieHoldsAcrossRest();
    testSameNoteSlideIsOneGate();
    testSlideCarriesAcrossTie();
    testPlayedStepDropsTie();
    testCpuTimingDelaysGate();
    testCpuTimingStopFlushesQueue();
    testPitchRotateKeepsRhythm();
    testShiftRotatesPattern();
    testShortestTurn();
    testTransposeRewritesNotes();
    testLiveTranspose();
    testPatternHold();
    testNumberedPreview();
    testTransposeKeepsPatternInRange();
    testSwingDelaysOffbeats();
    testSwingIsContinuous();
    testSwingKeepsSlideLegato();
    testSwingTieEndsInItsStep();
    testSwingReleasesBeforeNextNoteWithCpuTiming();
    testSwingHostStartMidPair();
    testSwingMidiClockNotQuantised();
    testHostLoopWrapKeepsSequencerRunning();
    testHostRealStopStopsSequencer();
    testHostClockWithoutPpqKeepsPlaying();
    testHostStalledPpqFallsBackToInternalClock();
    testHostTempoDoesNotOverwriteInternalTempo();
    testRerollPitchesKeepsRhythm();
    testRerollRhythmKeepsPitchOrder();
    testPitchLengthCyclesAcrossBars();
    testPitchLengthOffAndRotate();
    testPitchLengthFollowsHostPosition();
    testPitchPlayhead();
    testUndoRedoPattern();
    testUndoHistoryIsBounded();
    testStopReleasesNote();
    testTempoClamp();
    testRandomizeFillAndFlags();
    testRandomizeTieRule();
    testRandomizeSilencesHeldNote();

    if (failures == 0) std::printf ("all passed\n");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
