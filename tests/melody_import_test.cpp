#include "../src/MelodyImport.h"
#include <iostream>

int main (int argc, char** argv)
{
    using namespace MelodyImport;
    if (argc == 4)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        const auto result = MelodyImport::read (String (argv[1]) == "mixxx", argv[2], String (argv[3]).getIntValue());
        std::cerr << juce::Time::getMillisecondCounterHiRes() - start << " ms\n";
        std::cout << result << "\n";
        return 0;
    }
    const auto deck = juce::JSON::parse (R"({"position_us":2000000,"track_bpm":120})");
    const auto data = juce::JSON::parse (R"({"version":1,"notes":[
        {"start_s":0.5,"end_s":0.625,"midi_note":60},
        {"start_s":1.5,"end_s":1.625,"midi_note":64}]})");
    if (extract (deck, data, 1) != "OK E1 0 E1 0 - C1 0 C1 0 - C1 0 C1 0 - E1 0 E1 0") return 1;
    if (extract (deck, data, 2) != "Need 2 bars") return 2;
    if (encode (Notes (16, -1)) != "No notes") return 3;
    auto grid = juce::JSON::parse (R"({"beat_timestamps_us":[0,250000,500000,750000,1000000]})");
    auto withGrid = data.clone();
    withGrid.getDynamicObject()->setProperty ("bar_grid", grid);
    if (extract (deck, withGrid, 1) != "OK C1 0 C1 0 - C1 0 C1 0 - C1 0 C1 0 - C1 0 C1 0") return 4;
    return 0;
}
