// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "profiles.hpp"
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include <sys/types.h>

namespace kesame {
using Rules = std::vector<std::string>;
using Profile = std::map<std::string, Rules>;

inline std::map<std::string, Profile> profilesByName()
{
    std::map<std::string, Profile> result;
    std::istringstream input(profiles);
    std::string name;
    for (std::string line; std::getline(input, line); ) {
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            name = line.substr(1, line.size() - 2);
            continue;
        }
        const auto pos = line.find(' ');
        auto &rules = result[name][line.substr(0, pos)];
        const auto rule = line.substr(pos + 1);
        if (rule != "-") rules.push_back(rule);
    }
    return result;
}

inline bool matches(const std::filesystem::path &path, const Rules &expected)
{
    std::ifstream input(path);
    if (!input) return false;
    Rules found;
    for (std::string line; std::getline(input, line); ) {
        if (line.ends_with('\\')) return false;
        std::istringstream words(line);
        std::string type;
        if (!(words >> type) || type.starts_with('#')) continue;
        if (type == "account" || type == "session" || type == "password"
            || type == "-account" || type == "-session" || type == "-password") continue;
        if (type != "auth" && type != "-auth" && type != "@include") return false;
        for (std::string field; words >> field; ) type += " " + field;
        found.push_back(type);
    }
    // The optional capability module is present on some Ubuntu systems.
    if (path.filename() == "common-auth" && found.size() == expected.size() + 1
        && found.back() == "auth optional pam_cap.so") found.pop_back();
    return input.eof() && found == expected;
}

inline std::string layoutName(const std::filesystem::path &dir, uid_t uid,
                              const std::filesystem::path &vendor = "/usr/lib/pam.d")
{
    namespace fs = std::filesystem;
    for (auto suffix : {".rpmnew", ".pacnew", ".dpkg-dist", ".dpkg-new"})
        if (fs::exists(dir / ("kde" + std::string(suffix)))) return {};
    for (auto &[name, layout] : profilesByName()) {
        auto &main = layout.at("kde");
        auto enabled = main;
        enabled.push_back("-auth optional pam_kesame.so uid=" + std::to_string(uid));
        if (!matches(dir / "kde", enabled)) continue;
        for (const auto &[file, rules] : layout) {
            if (file != "kde" && !matches(dir / file, rules)) return {};
        }
        // A generated override must not mask a changed vendor auth policy.
        std::ifstream local(dir / "kde");
        std::string first;
        std::getline(local, first);
        if (first == "# Kesame vendor override v1" && !matches(vendor / "kde", main)) return {};
        return name;
    }
    return {};
}
inline bool supportedLayout(const std::filesystem::path &dir, uid_t uid)
{
    return !layoutName(dir, uid).empty();
}
}
