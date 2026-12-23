// SPDX-License-Identifier: GPL-3.0-only
#include "policy.hpp"
#include "layout.hpp"
#include "locales.hpp"
#include "runtime.hpp"

#ifdef KESAME_VENDOR_MODULE
#include <fstream>
#include <openssl/sha.h>
#include <vector>
#endif
#include <array>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <pwd.h>
#include <security/pam_ext.h>
#include <sys/stat.h>
#include <syslog.h>
#include <systemd/sd-login.h>
#include <unistd.h>

namespace {
std::string env(const char *key)
{
    const char *value = secure_getenv(key);
    return value ? value : "";
}

std::string sessionValue(auto query, const char *id)
{
    char *value = nullptr;
    if (query(id, &value) < 0 || !value) return {};
    std::unique_ptr<char, decltype(&free)> holder(value, free);
    return value;
}

#ifdef KESAME_VENDOR_MODULE
bool vendorUnchanged()
{
    struct stat s{};
    if (lstat(KESAME_VENDOR_MODULE, &s) || !S_ISREG(s.st_mode) || s.st_uid != 0
        || (s.st_mode & 0022) || s.st_size <= 0 || s.st_size > 1024 * 1024) return false;
    std::ifstream input(KESAME_VENDOR_MODULE, std::ios::binary);
    std::vector<unsigned char> data(s.st_size);
    if (!input.read(reinterpret_cast<char *>(data.data()), s.st_size) || input.peek() != EOF) return false;
    unsigned char digest[SHA256_DIGEST_LENGTH];
    if (!SHA256(data.data(), data.size(), digest)) return false;
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    for (auto byte : digest) {
        hex += digits[byte >> 4];
        hex += digits[byte & 15];
    }
    return hex == KESAME_VENDOR_SHA256;
}
#endif

bool trustedBackend()
{
    struct stat s{};
    return lstat(KDE_PAM_LIBRARY, &s) == 0 && S_ISREG(s.st_mode)
        && s.st_uid == 0 && !(s.st_mode & 0022);
}

bool lockerWorker()
{
    struct stat actual{}, expected{};
    return stat("/proc/self/exe", &actual) == 0
        && stat(KESAME_LOCKER, &expected) == 0
        && expected.st_uid == 0 && !(expected.st_mode & 0022)
        && actual.st_dev == expected.st_dev && actual.st_ino == expected.st_ino;
}

// Fixed messages only. Never log names, paths or environment values.
std::nullopt_t refuse(const pam_handle_t *pam, const char *reason)
{
    pam_syslog(pam, LOG_INFO, "Kesame skipped: %s", reason);
    return std::nullopt;
}
}

std::optional<kesame::Session> kesame::eligible(pam_handle_t *pamh, int argc, const char **argv)
{
    const uid_t uid = getuid();
    if (uid == 0 || geteuid() != uid || getgid() != getegid() || argc != 1
        || "uid=" + std::to_string(uid) != argv[0]) return refuse(pamh, "not the selected account");
    if (!lockerWorker()) return refuse(pamh, "unexpected screen locker executable");
#ifdef KESAME_UNSAFE_BACKEND
    return refuse(pamh, "KDE Wallet module incompatible with the screen locker");
#endif
#ifdef KESAME_VENDOR_MODULE
    if (!vendorUnchanged()) return refuse(pamh, "vendor KDE Wallet module changed, review private build");
#endif
    if (!trustedBackend()) return refuse(pamh, "KDE Wallet PAM module missing or unsafe");
    const auto layout = layoutName("/etc/pam.d", uid);
    if (layout.empty()) return refuse(pamh, "unsupported or changed PAM configuration");

    const void *name = nullptr;
    if (pam_get_item(pamh, PAM_USER, &name) != PAM_SUCCESS || !name) return refuse(pamh, "no PAM user");
    std::array<char, 16384> storage{};
    struct passwd pw{}, *result = nullptr;
    if (getpwuid_r(uid, &pw, storage.data(), storage.size(), &result) != 0 || !result
        || strcmp(pw.pw_name, static_cast<const char *>(name)) != 0) return refuse(pamh, "PAM user does not match the account");
    const std::string home(pw.pw_dir), user(pw.pw_name);
    if (!safeName(user) || !home.starts_with('/') || home.size() > 1024
        || home.find_first_of("\r\n") != std::string::npos || home != env("HOME")
        || (!env("XDG_DATA_HOME").empty() && env("XDG_DATA_HOME") != home + "/.local/share")) return refuse(pamh, "nonstandard home or data directory");

    const auto id = env("XDG_SESSION_ID");
    if (!safeName(id)) return refuse(pamh, "no usable session ID");
    const auto service = sessionValue(sd_session_get_service, id.c_str());
    uid_t owner{};
    if (sd_session_get_uid(id.c_str(), &owner) < 0 || owner != uid
        || sd_session_is_remote(id.c_str()) != 0 || sd_session_is_active(id.c_str()) != 1
        || sessionValue(sd_session_get_class, id.c_str()) != "user"
        || (service != "plasmalogin-autologin" && service != "sddm-autologin")
        || sessionValue(sd_session_get_type, id.c_str()) != "wayland"
        || env("XDG_SESSION_TYPE") != "wayland") return refuse(pamh, "not an active local Wayland autologin session");

    const auto runtime = "/run/user/" + std::to_string(uid);
    if (env("XDG_RUNTIME_DIR") != runtime || !owned(runtime, S_IFDIR))
        return refuse(pamh, "unexpected runtime directory");
    if (!owned(runtime + "/bus", S_IFSOCK)) return refuse(pamh, "missing or unsafe session bus");
    const auto display = waylandDisplay(runtime, secure_getenv("WAYLAND_DISPLAY"));
    if (display.empty()) return refuse(pamh, "missing, ambiguous or unsafe Wayland display");

    const auto base = home + "/.local/share/kwalletd/kdewallet";
    if (!owned(base + ".kwl", S_IFREG) || !owned(base + ".salt", S_IFREG))
        return refuse(pamh, "no classic password-protected kdewallet");

    // Only the desktop coordinates needed by ksecretd. Never forward the
    // worker's full environment (in particular, no private Wayland socket).
    std::string environment = "HOME=" + home + "\nUSER=" + user + "\nLOGNAME=" + user
        + "\nPATH=/usr/bin:/bin\nXDG_SESSION_TYPE=wayland\nXDG_CURRENT_DESKTOP=KDE"
          "\nXDG_RUNTIME_DIR=" + runtime + "\nDBUS_SESSION_BUS_ADDRESS=unix:path=" + runtime
        + "/bus\nXDG_SESSION_ID=" + id + "\nWAYLAND_DISPLAY=" + display + "\n"
        + localeSettings(env);
    return Session{runtime, id, environment, layout == "debian"};
}
