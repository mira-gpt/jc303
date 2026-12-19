#include "../src/MelodyImport.h"
#include <iostream>

int main (int argc, char** argv)
{
    using namespace MelodyImport;
    for (int cycle : { 16, 32 })
    {
        const std::vector<int> marks { 17, 83 };
        if (nextOne (15.75, .25, cycle, marks) != 17) return 17;
        if (nextOne (16.25, cycle - .25, cycle, marks) != 17) return 18;
        if (nextOne (17.01, cycle - 1.01, cycle, marks) != 17 + cycle) return 19;
        if (nextOne (82.5, cycle - .5, cycle, marks) != 83) return 20;
        if (nextOne (15.75, .25, cycle, {}) != 16) return 21;
        if (nextOne (cycle - .2, cycle - .1, cycle, {}) != cycle) return 22;
    }
    if (argc == 4)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        const String mode (argv[1]);
        const auto result = MelodyImport::read (! mode.startsWith ("furnace"), argv[2], String (argv[3]).getIntValue(),
                                                mode.startsWith ("bass") ? Part::Bass : mode.startsWith ("high") ? Part::High : Part::Melody, mode.contains ("glide"), mode.contains ("accent"),
                                                mode.contains ("next") ? 0.0 : -1.0);
        std::cerr << juce::Time::getMillisecondCounterHiRes() - start << " ms\n";
        std::cout << result << "\n";
        return 0;
    }
    const auto deck = juce::JSON::parse (R"({"position_us":2000000,"track_bpm":120})");
    const auto data = juce::JSON::parse (R"({"version":1,"notes":[
        {"start_s":0.5,"end_s":0.625,"midi_note":60},
        {"start_s":1.5,"end_s":1.625,"midi_note":64}]})");
    if (extract (deck, data, 1) != "OK 0 0 0 0 - C1 0 0 0 - 0 0 0 0 - E1 0 0 0") return 1;
    if (extract (deck, data, 2) != "Need 2 bars") return 2;
    if (encode (Notes (16, -1)) != "No notes") return 3;
    auto grid = juce::JSON::parse (R"({"beat_timestamps_us":[0,250000,500000,750000,1000000]})");
    auto withGrid = data.clone();
    withGrid.getDynamicObject()->setProperty ("bar_grid", grid);
    if (extract (deck, withGrid, 1) != "OK 0 0 0 0 - 0 0 0 0 - C1 C1 0 0 - 0 0 0 0") return 4;
    const auto full = juce::JSON::parse (R"({"version":1,"notes":[
        {"start_s":0,"end_s":2,"midi_note":60}]})");
    if (extract (deck, full, 1) != "OK C1 C1 C1 C1 - C1 C1 C1 C1 - C1 C1 C1 C1 - C1 C1 C1 C1") return 5;
    if (extract (deck, data, 1, Part::Bass) != "Reload in Mixxx") return 6;
    auto both = data.clone();
    both.getDynamicObject()->setProperty ("bass_notes", full["notes"]);
    if (extract (deck, both, 1, Part::Bass) != extract (deck, full, 1)) return 7;
    if (extract (deck, both, 1) != extract (deck, data, 1)) return 8;
    if (extract (deck, both, 1, Part::High) != "Reload in Mixxx") return 23;
    both.getDynamicObject()->setProperty ("high_notes", juce::JSON::parse (R"([{"start_s":0,"end_s":2,"midi_note":93}])"));
    if (! extract (deck, both, 1, Part::High).startsWith ("OK A1 A1 ")) return 24;
    const auto phrase = juce::JSON::parse (R"({"version":1,"notes":[
        {"start_s":0,"end_s":0.375,"midi_note":57,"level":0.5},
        {"start_s":0.5,"end_s":0.625,"midi_note":57,"level":0.1},
        {"start_s":0.625,"end_s":0.75,"midi_note":59,"level":0.1}]})");
    if (extract (deck, phrase, 1, Part::Melody, true, true) != "OK A1!/ A1/ A1 0 - A1 B1 0 0 - 0 0 0 0 - 0 0 0 0") return 9;
    if (! extract (deck, phrase, 1, Part::Melody, false, true).startsWith ("OK A1! A1 A1 0")) return 10;
    if (! extract (deck, phrase, 1, Part::Melody, true, false).startsWith ("OK A1/ A1/ A1 0")) return 11;
    const auto playing = juce::JSON::parse (R"({"position_us":1250000,"track_bpm":120,"duration_us":6000000})");
    auto future = juce::JSON::parse (R"({"version":1,"notes":[
        {"start_s":2,"end_s":2.125,"midi_note":62},
        {"start_s":3,"end_s":3.125,"midi_note":64},
        {"start_s":4,"end_s":4.125,"midi_note":65}]})");
    for (int pass = 0; pass < 2; ++pass)
    {
        const auto marks = juce::JSON::parse (R"({"beat_one_us":[1500000]})");
        if (! extract (playing, future, 1, Part::Melody, false, false, 15.5, 16, marks)
                .startsWith ("OK 0 0 0 0 - D1 ")) return 23;
        if (! extract (playing, future, 1, Part::Melody, false, false, 0).startsWith ("OK D1 ")) return 12;
        if (! extract (playing, future, 1, Part::Melody, false, false, 3.5).startsWith ("OK E1 ")) return 13;
        if (! extract (playing, future, 1, Part::Melody, false, false, 5.5).startsWith ("OK F1 ")) return 14;
        if (extract (playing, future, 2, Part::Melody, false, false, 5.5) != "End of track") return 15;
        future.getDynamicObject()->setProperty ("bar_grid", juce::JSON::parse (
            R"({"beat_timestamps_us":[0,500000,1000000,1500000,2000000,2500000,3000000,3500000,4000000,4500000,5000000,5500000,6000000]})"));
    }
    return 0;
}
