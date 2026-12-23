// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kesame {
inline bool safeName(std::string_view value)
{
    return !value.empty() && value.size() < 80
        && value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == value.npos
        && value != "." && value != "..";
}

inline bool owned(const std::string &path, mode_t kind)
{
    struct stat s{};
    return lstat(path.c_str(), &s) == 0 && s.st_uid == getuid()
        && (s.st_mode & S_IFMT) == kind
        && (kind != S_IFDIR || (s.st_mode & 0777) == 0700)
        && (kind != S_IFREG || (s.st_size > 0 && s.st_nlink == 1));
}

// KWin holds an exclusive flock for the lifetime of the public socket.
// A stale socket and an unlocked file are insufficient. Never wait in PAM.
inline bool waylandLockHeld(const std::string &path)
{
    const int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat s{};
    const bool held = fstat(fd, &s) == 0 && S_ISREG(s.st_mode)
        && s.st_uid == getuid() && s.st_nlink == 1
        && flock(fd, LOCK_SH | LOCK_NB) < 0 && errno == EWOULDBLOCK;
    close(fd);
    return held;
}

// On startup KWin can give the locker a private WAYLAND_SOCKET before it
// exports WAYLAND_DISPLAY. Only discover a display if the variable is absent.
inline std::string waylandDisplay(const std::string &runtime, const char *supplied)
{
    if (supplied) {
        if (!safeName(supplied) || !owned(runtime + "/" + supplied, S_IFSOCK)) return {};
        return supplied;
    }

    std::string display;
    constexpr std::string_view prefix = "wayland-";
    std::error_code error;
    for (std::filesystem::directory_iterator it(runtime, error), end; it != end; it.increment(error)) {
        const auto name = it->path().filename().string();
        if (!name.starts_with(prefix) || name.size() == prefix.size()
            || name.find_first_not_of("0123456789", prefix.size()) != name.npos) continue;
        if (!display.empty() || !safeName(name) || !owned(it->path(), S_IFSOCK)) return {};
        display = name;
    }
    if (error || display.empty() || !waylandLockHeld(runtime + "/" + display + ".lock")) return {};
    return display;
}
}
