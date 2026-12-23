// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string>
#include <string_view>

namespace kesame {
// Accept names such as "fr_FR.UTF-8", "sr_RS@latin" or "fr:en_US".
// Slashes are refused because libc could treat the value as a path.
inline bool safeLocale(std::string_view value)
{
    return !value.empty() && value.size() < 128
        && value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.@:") == value.npos;
}

// Language settings for KDE Wallet's own windows. Invalid values are left out.
inline std::string localeSettings(auto lookup)
{
    std::string result;
    for (const char *key : {"LANG", "LANGUAGE", "LC_ALL", "LC_ADDRESS", "LC_COLLATE", "LC_CTYPE",
                            "LC_IDENTIFICATION", "LC_MEASUREMENT", "LC_MESSAGES", "LC_MONETARY",
                            "LC_NAME", "LC_NUMERIC", "LC_PAPER", "LC_TELEPHONE", "LC_TIME"}) {
        const std::string value = lookup(key);
        if (safeLocale(value)) result += std::string(key) + "=" + value + "\n";
    }
    return result;
}
}
