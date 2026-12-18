#pragma once
#include <juce_core/juce_core.h>
#include <charconv>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>

namespace DjAccess
{
    constexpr gid_t kInvalidDjGroup = static_cast<gid_t> (-1);

    inline std::optional<gid_t> djControlGroup()
    {
        const auto value = juce::SystemStats::getEnvironmentVariable ("DJ_CONTROL_GID", {}).toStdString();
        if (value.empty())
            return std::nullopt;
        gid_t gid = kInvalidDjGroup;
        const auto result = std::from_chars (value.data(), value.data() + value.size(), gid);
        if (result.ec != std::errc {} || result.ptr != value.data() + value.size() || gid == kInvalidDjGroup)
            return kInvalidDjGroup;
        if (gid == ::getegid())
            return gid;
        const int count = ::getgroups (0, nullptr);
        if (count > 0)
        {
            std::vector<gid_t> groups (static_cast<std::size_t> (count));
            const int found = ::getgroups (count, groups.data());
            if (found >= 0 && std::find (groups.begin(), groups.begin() + found, gid) != groups.begin() + found)
                return gid;
        }
        return kInvalidDjGroup;
    }

    inline bool djControlDirectory (const juce::File& dir, std::optional<gid_t> group)
    {
        struct stat info {};
        return ::lstat (dir.getFullPathName().toRawUTF8(), &info) == 0 && S_ISDIR (info.st_mode)
            && (group ? *group != kInvalidDjGroup && info.st_gid == *group && (info.st_mode & 02077) == 02070
                      : info.st_uid == ::geteuid() && (info.st_mode & 077) == 0);
    }
}
