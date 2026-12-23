// SPDX-License-Identifier: GPL-3.0-only
#include "runtime.hpp"
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>

namespace {
struct Fd {
    int value;
    ~Fd() { if (value >= 0) close(value); }
};

bool listenAt(int fd, const std::string &path)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof(address.sun_path)) return false;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    return bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0
        && listen(fd, 1) == 0;
}
}

int main()
{
    namespace fs = std::filesystem;
    using kesame::waylandDisplay;
    char pattern[] = "/tmp/kesame-wayland-XXXXXX";
    if (!mkdtemp(pattern)) return 1;
    const std::string dir = pattern;
    struct Cleanup {
        std::string dir;
        ~Cleanup() { fs::remove_all(dir); }
    } cleanup{dir};

    const auto path = dir + "/wayland-12";
    const auto lockPath = path + ".lock";
    const Fd first{socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)};
    const Fd second{socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)};
    if (!waylandDisplay(dir, nullptr).empty() || !listenAt(first.value, path)) return 2;
    if (!waylandDisplay(dir, nullptr).empty()) return 3;
    const Fd lock{open(lockPath.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600)};
    if (lock.value < 0 || !waylandDisplay(dir, nullptr).empty()) return 4;
    if (flock(lock.value, LOCK_EX | LOCK_NB) != 0) return 5;
    if (waylandDisplay(dir, nullptr) != "wayland-12") return 6;

    // An explicit but invalid display must never trigger discovery.
    for (auto value : {"", "wayland-3", "../wayland-12", "wayland-12.lock", "wayland-12\n"}) {
        if (!waylandDisplay(dir, value).empty()) return 7;
    }
    if (!listenAt(second.value, dir + "/wayland-2")) return 8;
    if (!waylandDisplay(dir, nullptr).empty() || waylandDisplay(dir, "wayland-12") != "wayland-12") return 9;
    fs::remove(dir + "/wayland-2");

    fs::rename(lockPath, dir + "/other.lock");
    fs::create_symlink("other.lock", lockPath);
    if (!waylandDisplay(dir, nullptr).empty()) return 10;
    fs::remove(lockPath);
    fs::rename(dir + "/other.lock", lockPath);
    fs::rename(path, dir + "/private");
    fs::create_symlink("private", path);
    if (!waylandDisplay(dir, nullptr).empty() || !waylandDisplay(dir, "wayland-12").empty()) return 11;
    fs::remove(path);
    fs::rename(dir + "/private", path);
    if (waylandDisplay(dir, nullptr) != "wayland-12") return 12;
    if (flock(lock.value, LOCK_UN) != 0 || !waylandDisplay(dir, nullptr).empty()) return 13;
    return 0;
}
