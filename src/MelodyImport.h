#pragma once
#include "DjAccess.h"
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sstream>

namespace MelodyImport
{
using juce::String;
using juce::var;
using Notes = std::vector<int>;
enum class Part { Melody = 1, Bass, High };

struct Descriptor
{
    int fd;
    ~Descriptor() { if (fd >= 0) ::close (fd); }
};

inline String request (bool mixxx, const String& command)
{
    using juce::SystemStats;
    const auto dir = SystemStats::getEnvironmentVariable ("JC303_PATTERN_DIR", {});
    const auto path = mixxx ? SystemStats::getEnvironmentVariable ("MIXXX_LOCAL_SOCKET", dir + "/mixxx.sock")
                            : SystemStats::getEnvironmentVariable ("FURNACE_CONTROL_DIR", dir) + "/furnace.sock";
    sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    if (! path.startsWithChar ('/') || path.getNumBytesAsUTF8() >= sizeof addr.sun_path)
        return {};
    std::strcpy (addr.sun_path, path.toRawUTF8());
    const auto group = DjAccess::djControlGroup();
    struct stat st {};
    if (! DjAccess::djControlDirectory (juce::File (path).getParentDirectory(), group)
        || ::lstat (addr.sun_path, &st) || ! S_ISSOCK (st.st_mode)
        || (group ? st.st_gid != *group || (st.st_mode & 017) || ! (st.st_mode & 040)
                  : st.st_uid != ::geteuid() || (st.st_mode & 077)))
        return {};

    Descriptor client { ::socket (AF_UNIX, (mixxx ? SOCK_STREAM : SOCK_SEQPACKET) | SOCK_CLOEXEC, 0) };
    const timeval timeout { 1, 0 };
    if (client.fd < 0
        || ::setsockopt (client.fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout)
        || ::setsockopt (client.fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout)
        || ::connect (client.fd, reinterpret_cast<sockaddr*> (&addr), sizeof addr))
        return {};
    const auto size = command.getNumBytesAsUTF8();
    if (::send (client.fd, command.toRawUTF8(), size, MSG_NOSIGNAL) != static_cast<ssize_t> (size))
        return {};

    char bytes[16384];
    std::string response;
    while (response.size() < 1024 * 1024)
    {
        const auto n = ::recv (client.fd, bytes, sizeof bytes, 0);
        if (n <= 0) break;
        const auto* end = static_cast<const char*> (std::memchr (bytes, '\n', size_t (n)));
        response.append (bytes, end ? size_t (end - bytes) : size_t (n));
        if (! mixxx || end)
            return String::fromUTF8 (response.data(), int (response.size()));
    }
    return {};
}

inline String encode (const Notes& notes, bool glide = false, const std::vector<double>& levels = {})
{
    Notes pitches;
    for (int n : notes) if (n >= 0) pitches.push_back (n);
    if (pitches.empty()) return "No notes";
    std::sort (pitches.begin(), pitches.end());
    std::vector<double> loudness;
    for (double level : levels) if (level > 0) loudness.push_back (level);
    std::sort (loudness.begin(), loudness.end());
    const double threshold = loudness.empty() ? 0 : 1.414214 * loudness[(loudness.size() - 1) / 2];
    const int shift = 12 * (3 - pitches[(pitches.size() - 1) / 2] / 12);
    constexpr const char* names[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
    String out = "OK ";
    for (size_t i = 0; i < notes.size(); ++i)
    {
        if (i) out << (i % 16 == 0 ? "|" : i % 4 == 0 ? " - " : " ");
        if (notes[i] < 0) { out << "0"; continue; }
        int pitch = notes[i] + shift;
        while (pitch < 24) pitch += 12;
        while (pitch > 71) pitch -= 12;
        out << names[pitch % 12] << (pitch / 12 - 2);
        if (threshold > 0 && i < levels.size() && levels[i] >= threshold) out << "!";
        if (glide && i + 1 < notes.size() && notes[i] == notes[i + 1]) out << "/";
    }
    return out;
}

inline String furnace (const String& source, int slots, bool glide)
{
    if (slots == 0)
    {
        const int count = request (false, "status").fromFirstOccurrenceOf ("channels=", false, false).getIntValue();
        return count >= 1 && count <= 128 ? "COUNT " + String (count) : "Unavailable";
    }
    std::string mask;
    for (const auto& channel : juce::StringArray::fromTokens (source, ",", ""))
    {
        const auto ch = channel.getIntValue();
        if (ch < 1 || ch > 128) return "Invalid channel";
        if (mask.size() < static_cast<size_t> (ch)) mask.resize (static_cast<size_t> (ch), '0');
        mask[static_cast<size_t> (ch - 1)] = '1';
    }
    const auto response = request (false, "melodybank " + String (slots) + " " + String (mask));
    if (! response.startsWith ("ok ")) return "Check Furnace";
    std::istringstream input (response.substring (3).toStdString());
    Notes notes (static_cast<size_t> (slots * 16));
    for (auto& n : notes)
        if (! (input >> n) || n < -1 || n >= 180) return "Invalid notes";
    return encode (notes, glide);
}

inline bool number (const var& v, double limit, bool integer = false)
{
    return (v.isInt() || v.isInt64() || (! integer && v.isDouble()))
        && static_cast<double> (v) >= 0 && static_cast<double> (v) <= limit;
}

inline int nextOne (double beat, double ahead, int cycle, const std::vector<int>& marks)
{
    const double red = beat + ahead;
    const int fallback = std::max (int (beat) + 1, int (std::round (red)));
    if (cycle < 1 || cycle > 127) return fallback;
    // A red 1 may already have passed while its blue deck marker is still ahead.
    for (double target : { red - cycle, red })
    {
        if (target < beat - 1) continue;
        int best = -1;
        for (int i = std::max (0, int (std::ceil (target - 1))); i <= target + 1; ++i)
        {
            if (i <= beat) continue;
            const auto next = std::upper_bound (marks.begin(), marks.end(), i);
            if (next == marks.begin() && next != marks.end() && *next <= target + 1) continue;
            const int anchor = next == marks.begin() ? 0 : *std::prev (next);
            if ((i - anchor) % cycle != 0) continue;
            if (best < 0 || std::abs (i - target) < std::abs (best - target)) best = i;
        }
        if (best >= 0) return best;
    }
    return fallback;
}

inline String extract (const var& deck, const var& data, int slots, Part part = Part::Melody,
                       bool glide = false, bool autoAccent = false, double ahead = -1,
                       int cycle = 0, const var& saved = {})
{
    constexpr double maxUs = 360000000000.0;
    const auto bad = "Bad analysis";
    const auto wait = slots == 1 ? String ("Wait 1 bar") : "Need " + String (slots) + " bars";
    if (! number (deck["position_us"], maxUs, true)) return "No track";
    const juce::Identifier key (part == Part::High ? "high_notes" : part == Part::Bass ? "bass_notes" : "notes");
    if (part != Part::Melody && ! data.hasProperty (key)) return "Reload in Mixxx";
    const auto* events = data[key].getArray();
    const double position = deck["position_us"];
    const bool live = deck.hasProperty ("bar_grid");
    const auto& grid = live ? deck["bar_grid"] : data["bar_grid"];
    if (! number (data["version"], 1, true) || int (data["version"]) != 1
        || ! events || ((live || data.hasProperty ("bar_grid")) && ! grid.isObject()))
        return bad;
    std::vector<double> beats;
    if (grid.hasProperty ("beat_timestamps_us"))
    {
        const auto* times = grid["beat_timestamps_us"].getArray();
        if (! times) return bad;
        for (const auto& t : *times)
        {
            if (! number (t, maxUs, true) || (! beats.empty() && double (t) <= beats.back())) return bad;
            beats.push_back (double (t));
        }
    }

    // Negative: previous bars. Zero: no numbered clock, use loop boundaries.
    // Positive: remaining MIDI beats, snapped to the nearest deck beat.
    const int span = slots * 4;
    const auto firstBeat = [&] (double beat, double period)
    {
        if (ahead < 0) return int (std::floor (beat / 4)) * 4 - span;
        if (beat < 0) return 0;
        if (ahead == 0) return (int (beat) / span + 1) * span;
        std::vector<int> marks;
        if (const auto* stamps = saved["beat_one_us"].getArray())
        {
            for (const auto& stamp : *stamps)
            {
                if (! number (stamp, 86400000000.0, true)) continue;
                int index;
                if (period > 0)
                    index = int (std::round ((double (stamp) - (beats.empty() ? 0 : beats.front())) / period));
                else
                {
                    const auto it = std::lower_bound (beats.begin(), beats.end(), double (stamp));
                    if (it == beats.end()) continue;
                    index = int (it - beats.begin());
                    if (index && double (stamp) - beats[index-1] < beats[index] - double (stamp)) --index;
                }
                if (index >= 0 && (marks.empty() || index > marks.back())) marks.push_back (index);
            }
        }
        return nextOne (beat, ahead, cycle, marks);
    };
    const int count = slots * 16;
    std::vector<double> edges;
    if (beats.size() >= 5 && double (grid.getProperty ("beats_per_bar", 4)) == 4)
    {
        const int beat = int (std::upper_bound (beats.begin(), beats.end(), position) - beats.begin()) - 1;
        const double phase = beat >= 0 && beat + 1 < int (beats.size())
                ? (position - beats[beat]) / (beats[beat+1] - beats[beat]) : 0;
        const int first = firstBeat (beat + phase, 0);
        if (first < 0) return wait;
        const int end = first + span;
        if (end >= int (beats.size())) return "End of track";
        for (size_t i = size_t (first); i < size_t (end); ++i)
            for (int j = 0; j < 4; ++j)
                edges.push_back (beats[i] + (beats[i+1] - beats[i]) * j / 4);
        edges.push_back (beats[size_t (end)]);
    }
    else
    {
        if (! number (deck["track_bpm"], 1000) || double (deck["track_bpm"]) < 1) return "No beat grid";
        const double duration = 240000000.0 / double (deck["track_bpm"]);
        const double origin = beats.empty() ? 0 : beats.front();
        const double period = duration / 4;
        const int first = firstBeat ((position - origin + 0.5) / period, period);
        if (first < 0) return wait;
        const double start = origin + first * period;
        if (ahead >= 0 && double (deck["duration_us"]) > 0
            && start + slots * duration > double (deck["duration_us"]) + 0.5) return "End of track";
        for (int i = 0; i <= count; ++i) edges.push_back (start + duration * i / 16);
    }

    Notes notes (size_t (count), -1);
    std::vector<double> overlap (notes.size(), 0);
    std::vector<double> levels (autoAccent ? notes.size() : 0, 0);
    std::vector<int> owners (notes.size(), -1);
    int eventIndex = -1;
    for (const auto& event : *events)
    {
        ++eventIndex;
        if (! number (event["start_s"], maxUs / 1e6) || ! number (event["end_s"], maxUs / 1e6)
            || ! number (event["midi_note"], 127, true)) return bad;
        const double start = std::nearbyint (double (event["start_s"]) * 1e6);
        const double end = std::nearbyint (double (event["end_s"]) * 1e6);
        const int pitch = event["midi_note"];
        if (end <= start) return bad;
        if (end <= edges.front() || start >= edges.back()) continue;
        for (size_t i = 0; i < notes.size() && edges[i] < end; ++i)
        {
            const double length = std::min (end, edges[i+1]) - std::max (start, edges[i]);
            if (length > 0 && (length > overlap[i] || (length == overlap[i] && pitch > notes[i])))
            {
                overlap[i] = length;
                notes[i] = pitch;
                if (autoAccent)
                {
                    owners[i] = eventIndex;
                    levels[i] = number (event["level"], 16) ? double (event["level"]) : 0;
                }
            }
        }
    }
    // Keep every sixteenth; steps without a detected note stay rests.
    // Measure each detected note once, even when it spans several steps.
    for (size_t i = 1; i < levels.size(); ++i)
        if (owners[i] == owners[i - 1]) levels[i] = 0;
    return encode (notes, glide, levels);
}

inline String read (bool mixxx, const String& source, int slots, Part part = Part::Melody,
                    bool glide = false, bool autoAccent = false, double ahead = -1, int cycle = 0)
{
    if (slots < 0 || slots > 8) return "Invalid length";
    if (! mixxx) return furnace (source, slots, glide);
    const int deckNumber = source.getIntValue();
    if (deckNumber < 1 || deckNumber > 4) return "No track";
    auto state = juce::JSON::parse (request (true, "melody " + String (deckNumber) + "\n"));
    if (state["error"].toString() == "unknown command")
        state = juce::JSON::parse (request (true, "watch_visuals\n"));
    const auto* decks = state["decks"].getArray();
    if (! decks || ! bool (state["ok"])) return "No Mixxx";
    for (const auto& deck : *decks)
    {
        if (int (deck["deck"]) != source.getIntValue() || ! bool (deck["loaded"])) continue;
        const auto path = deck["path"].toString();
        if (! path.startsWithChar ('/')) return "No track";
        Descriptor file { ::open ((path + ".mixxx.json").toRawUTF8(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW) };
        if (file.fd < 0) return errno == ENOENT ? "No analysis" : "Bad analysis";
        struct stat st {};
        if (::fstat (file.fd, &st) || ! S_ISREG (st.st_mode) || st.st_size <= 0 || st.st_size > 16 * 1024 * 1024)
            return "Bad analysis";
        std::string bytes (size_t (st.st_size), '\0');
        if (::read (file.fd, bytes.data(), bytes.size()) != st.st_size) return "Bad analysis";
        var saved;
        if (ahead > 0 && cycle > 0)
        {
            Descriptor marks { ::open ((path + ".beat1.json").toRawUTF8(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW) };
            if (marks.fd >= 0 && ! ::fstat (marks.fd, &st) && S_ISREG (st.st_mode)
                && st.st_size > 0 && st.st_size <= 65536)
            {
                std::string json (size_t (st.st_size), '\0');
                if (::read (marks.fd, json.data(), json.size()) == st.st_size)
                {
                    const auto parsed = juce::JSON::parse (String::fromUTF8 (json.data(), int (json.size())));
                    if (int (parsed["mixxx_deck_beat"]) == 1) saved = parsed;
                }
            }
        }
        return extract (deck, juce::JSON::parse (String::fromUTF8 (bytes.data(), int (bytes.size()))),
                        slots, part, glide, autoAccent, ahead, cycle, saved);
    }
    return "No track";
}
}
