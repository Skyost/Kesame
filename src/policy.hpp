// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <optional>
#include <string>
#include <security/pam_modules.h>

namespace kesame {
struct Session {
    std::string runtime;
    std::string id;
    std::string environment;
    bool preparedByKDE = false;
    std::string marker() const { return runtime + "/kesame-" + id + ".once"; }
    bool operator==(const Session &) const = default;
};

std::optional<Session> eligible(pam_handle_t *, int argc, const char **argv);
}
