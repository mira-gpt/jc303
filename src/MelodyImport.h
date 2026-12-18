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
    size_t used = 0;
    while (used < sizeof bytes)
    {
        const auto n = ::recv (client.fd, bytes + used, sizeof bytes - used, 0);
        if (n <= 0) break;
        used += static_cast<size_t> (n);
        if (! mixxx || std::memchr (bytes, '\n', used))
            return String::fromUTF8 (bytes, static_cast<int> (used)).upToFirstOccurrenceOf ("\n", false, false);
    }
    return {};
}

inline String encode (const Notes& notes)
{
    Notes pitches;
    for (int n : notes) if (n >= 0) pitches.push_back (n);
    if (pitches.empty()) return "No notes";
    std::sort (pitches.begin(), pitches.end());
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
    }
    return out;
}

inline String furnace (const String& source, int slots)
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
    return encode (notes);
}

inline bool number (const var& v, double limit, bool integer = false)
{
    return (v.isInt() || v.isInt64() || (! integer && v.isDouble()))
        && static_cast<double> (v) >= 0 && static_cast<double> (v) <= limit;
}

inline String extract (const var& deck, const var& data, int slots)
{
    constexpr double maxUs = 360000000000.0;
    const auto bad = "Bad analysis";
    const auto wait = slots == 1 ? String ("Wait 1 bar") : "Need " + String (slots) + " bars";
    if (! number (deck["position_us"], maxUs, true)) return "No track";
    const double position = deck["position_us"];
    const auto& grid = data["bar_grid"];
    if (! number (data["version"], 1, true) || int (data["version"]) != 1
        || ! data["notes"].isArray() || (data.hasProperty ("bar_grid") && ! grid.isObject()))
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

    // End at the most recent downbeat; never copy the partial bar under the playhead.
    const int count = slots * 16;
    std::vector<double> edges;
    if (beats.size() >= 5 && double (grid.getProperty ("beats_per_bar", 4)) == 4)
    {
        const int beat = int (std::upper_bound (beats.begin(), beats.end(), position) - beats.begin()) - 1;
        const int end = beat / 4 * 4;
        if (end < slots * 4) return wait;
        for (size_t i = size_t (end - slots * 4); i < size_t (end); ++i)
            for (int j = 0; j < 4; ++j)
                edges.push_back (beats[i] + (beats[i+1] - beats[i]) * j / 4);
        edges.push_back (beats[size_t (end)]);
    }
    else
    {
        if (! number (deck["track_bpm"], 1000) || double (deck["track_bpm"]) < 1) return "No beat grid";
        const double duration = 240000000.0 / double (deck["track_bpm"]);
        const double origin = beats.empty() ? 0 : beats.front();
        int bars = int ((position - origin) / duration);
        if (std::nearbyint (origin + (bars + 1) * duration) <= position) ++bars;
        if (bars < slots) return wait;
        const double start = origin + (bars - slots) * duration;
        for (int i = 0; i <= count; ++i) edges.push_back (start + duration * i / 16);
    }

    Notes notes (size_t (count), -1);
    std::vector<double> overlap (notes.size(), 0);
    for (const auto& event : *data["notes"].getArray())
    {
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
            }
        }
    }
    // Carry pitch through rests, leaving alternate steps free for hand edits.
    const auto last = std::find_if (notes.rbegin(), notes.rend(), [] (int n) { return n >= 0; });
    if (last == notes.rend()) return "No notes";
    int held = *last;
    for (size_t i = 0; i < notes.size(); ++i)
    {
        if (notes[i] >= 0) held = notes[i];
        notes[i] = i % 2 ? -1 : held;
    }
    return encode (notes);
}

inline String read (bool mixxx, const String& source, int slots)
{
    if (slots < 0 || slots > 8) return "Invalid length";
    if (! mixxx) return furnace (source, slots);
    const auto state = juce::JSON::parse (request (true, "watch_visuals\n"));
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
        return extract (deck, juce::JSON::parse (String::fromUTF8 (bytes.data(), int (bytes.size()))), slots);
    }
    return "No track";
}
}
