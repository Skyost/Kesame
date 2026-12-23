// SPDX-License-Identifier: GPL-3.0-only
#include "layout.hpp"
#include "locales.hpp"
#include <iostream>
#include <unistd.h>
int main()
{
    namespace fs = std::filesystem;
    const auto dir = fs::current_path() / ("layout-" + std::to_string(getpid()));
    if (!fs::create_directory(dir)) return 1;
    struct Cleanup {
        fs::path d;
        ~Cleanup() {
            for (const auto &item : fs::directory_iterator(d)) fs::remove(item.path());
            fs::remove(d);
        }
    } cleanup{dir};
    std::ofstream(dir / "kde") << "# Fedora\nauth substack password-auth\nauth include postlogin\n"
                                  "session optional pam_umask.so\n-auth optional pam_kesame.so uid=1000\n";
    std::ofstream(dir / "password-auth") << "auth required pam_env.so\nauth required pam_faildelay.so delay=2000000\n"
                                             "auth    sufficient pam_unix.so nullok\nauth required pam_deny.so\n";
    using kesame::supportedLayout;
    if (supportedLayout(dir, 1000)) return 2;
    std::ofstream(dir / "postlogin") << "session optional pam_umask.so\n";
    if (!supportedLayout(dir, 1000) || supportedLayout(dir, 1001)) return 3;
    std::ofstream(dir / "kde.rpmnew") << "new version\n";
    if (supportedLayout(dir, 1000)) return 4;
    fs::remove(dir / "kde.rpmnew");
    std::ofstream(dir / "password-auth", std::ios::app) << "auth required pam_deny.so\n";
    if (supportedLayout(dir, 1000)) return 5;
    for (const auto &[name, layout] : kesame::profilesByName()) {
        for (const auto &[file, rules] : layout) {
            std::ofstream out(dir / file);
            for (const auto &rule : rules) out << rule << "\n";
            if (file == "kde") out << "-auth optional pam_kesame.so uid=1000\n";
        }
        if (kesame::layoutName(dir, 1000) != name) return 6;
        if (name == "debian") {
            std::ofstream(dir / "common-auth", std::ios::app) << "auth optional pam_cap.so\n";
            if (kesame::layoutName(dir, 1000) != name) return 7;
        }
        std::ofstream(dir / "kde", std::ios::app) << "auth required pam_deny.so\n";
        if (supportedLayout(dir, 1000)) return 8;
    }
    const std::map<std::string, std::string> locales{{"LANG", "fr_FR.UTF-8"}, {"LANGUAGE", "fr:en_US"},
        {"LC_TIME", "/tmp/locale"}, {"LC_PAPER", "C\nPATH=/tmp"}, {"LC_NAME", "sr_RS@latin"}};
    const auto settings = kesame::localeSettings([&](const char *key) {
        const auto found = locales.find(key);
        return found == locales.end() ? std::string() : found->second;
    });
    if (settings != "LANG=fr_FR.UTF-8\nLANGUAGE=fr:en_US\nLC_NAME=sr_RS@latin\n") return 9;
    return 0;
}
