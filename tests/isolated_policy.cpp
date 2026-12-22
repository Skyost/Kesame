// SPDX-License-Identifier: GPL-3.0-only
// Test-only alternative to the logind/locker checks. Never installed.
#include "policy.hpp"
#include <cstdlib>
#include <pwd.h>
#include <string_view>
#include <unistd.h>

std::optional<kesame::Session> kesame::eligible(pam_handle_t *, int, const char **)
{
    const auto *user = getpwuid(getuid());
    if (!user || std::string_view(user->pw_name) != "fixture"
        || std::string_view(user->pw_dir) != "/home/fixture"
        || access("/kesame-fixture", F_OK) != 0 || !getenv("DBUS_SESSION_BUS_ADDRESS")
        || !getenv("XDG_RUNTIME_DIR") || std::string_view(getenv("XDG_RUNTIME_DIR")) != "/run/fake") return {};
    return Session{"/run/fake", "test",
        std::string("HOME=/home/fixture\nUSER=fixture\nLOGNAME=fixture\nPATH=/usr/bin:/bin\n")
        + "QT_QPA_PLATFORM=offscreen\nXDG_RUNTIME_DIR=/run/fake\nDBUS_SESSION_BUS_ADDRESS="
        + getenv("DBUS_SESSION_BUS_ADDRESS") + "\n"};
}
