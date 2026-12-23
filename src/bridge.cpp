// SPDX-License-Identifier: GPL-3.0-only
#include "policy.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <memory>
#include <security/pam_ext.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <syslog.h>
#include <unistd.h>

namespace {
constexpr char transaction[] = "kesame/transaction/v1";
constexpr char loginSocket[] = "PAM_KWALLET5_LOGIN";
using Hook = int (*)(pam_handle_t *, int, int, const char **);

struct Attempt {
    kesame::Session session;
    Hook start;
    bool consumed = false;
};

struct Fd {
    int value;
    ~Fd() { if (value >= 0) close(value); }
};

bool correctService(pam_handle_t *pam)
{
    const void *name = nullptr;
    return pam_get_item(pam, PAM_SERVICE, &name) == PAM_SUCCESS && name
        && strcmp(static_cast<const char *>(name), "kde") == 0
        && !pam_getenv(pam, loginSocket) && !getenv(loginSocket);
}

Attempt *current(pam_handle_t *pam)
{
    const void *value = nullptr;
    if (pam_get_data(pam, transaction, &value) != PAM_SUCCESS) return nullptr;
    return static_cast<Attempt *>(const_cast<void *>(value));
}

void release(pam_handle_t *, void *data, int)
{
    delete static_cast<Attempt *>(data);
}

void prepare(pam_handle_t *pam, int flags, int argc, const char **argv)
{
    // One worker can retry with the same PAM handle after an incorrect password.
    if (auto *old = current(pam)) old->consumed = true;
    if (!correctService(pam) || (flags & PAM_SILENT)) return;
    auto session = kesame::eligible(pam, argc, argv);
    if (!session || access(session->marker().c_str(), F_OK) == 0) return;

    // KDE owns all authentication material and its own PAM cleanup callbacks.
    // Keep its DSO mapped through pam_end, even on an aborted unlock.
    static void *backend = dlopen(KDE_PAM_LIBRARY, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!backend) {
        pam_syslog(pam, LOG_WARNING, "Kesame could not load the KDE Wallet PAM module");
        return;
    }
    auto prepareWallet = reinterpret_cast<Hook>(dlsym(backend, "pam_sm_authenticate"));
    auto startWallet = reinterpret_cast<Hook>(dlsym(backend, "pam_sm_open_session"));
    if (!prepareWallet || !startWallet) {
        pam_syslog(pam, LOG_WARNING, "Kesame found an incompatible KDE Wallet PAM module");
        return;
    }
    auto attempt = std::make_unique<Attempt>(Attempt{*session, startWallet});
    // Debian and Ubuntu already run the native auth hook earlier in this stack.
    const int rc = session->preparedByKDE ? PAM_IGNORE : prepareWallet(pam, flags, 0, nullptr);
    // The KDE optional module normally returns PAM_IGNORE, even on success.
    if (rc != PAM_IGNORE && rc != PAM_SUCCESS) return;
    if (pam_set_data(pam, transaction, attempt.get(), release) == PAM_SUCCESS)
        attempt.release();
}

// KDE's login helper normally sends the desktop environment at session
// startup. That phase has already passed. This socket carries no password or
// key. KDE uses its own private channel for the actual wallet operation.
bool finishStartup(pam_handle_t *pam, const kesame::Session &session)
{
    const char *path = pam_getenv(pam, loginSocket);
    const auto expected = session.runtime + "/kwallet5.socket";
    sockaddr_un addr{};
    struct stat s{};
    if (!path || expected != path || expected.size() >= sizeof(addr.sun_path)
        || lstat(path, &s) != 0 || !S_ISSOCK(s.st_mode) || s.st_uid != getuid()) return false;
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, expected.size() + 1);
    Fd fd{socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)};
    if (fd.value < 0 || connect(fd.value, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0)
        return false;
    ucred peer{};
    socklen_t len = sizeof(peer);
    if (getsockopt(fd.value, SOL_SOCKET, SO_PEERCRED, &peer, &len) != 0
        || len != sizeof(peer) || peer.uid != getuid()) return false;
    const auto &data = session.environment;
    return send(fd.value, data.data(), data.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(data.size());
}

void refresh(pam_handle_t *pam, int flags, int argc, const char **argv)
{
    auto *attempt = current(pam);
    if (!attempt || attempt->consumed || flags != PAM_REFRESH_CRED) return;
    attempt->consumed = true;
    if (!correctService(pam)) return;
    auto session = kesame::eligible(pam, argc, argv);
    if (!session) return;
    if (*session != attempt->session) {
        pam_syslog(pam, LOG_NOTICE, "Kesame skipped: session changed during authentication");
        return;
    }
    const char *runtime = pam_getenv(pam, "XDG_RUNTIME_DIR");
    if (runtime && *runtime && session->runtime != runtime) {
        pam_syslog(pam, LOG_NOTICE, "Kesame skipped: conflicting PAM runtime directory");
        return;
    }

    // Exclusive creation covers repeated unlocks and concurrent workers.
    // The marker means "attempted", never "authenticated" or "opened".
    Fd once{open(session->marker().c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600)};
    if (once.value < 0) {
        if (errno != EEXIST) pam_syslog(pam, LOG_WARNING, "Kesame could not create its session marker: %s", strerror(errno));
        return;
    }

    // Only call KDE's session hook. Opening the system PAM session again
    // would repeat unrelated login actions (including session accounting).
    if (attempt->start(pam, 0, 0, nullptr) != PAM_SUCCESS || !finishStartup(pam, *session))
        pam_syslog(pam, LOG_NOTICE, "Kesame could not complete KDE Wallet startup");
    else
        pam_syslog(pam, LOG_INFO, "Kesame requested KDE Wallet startup");
}
}

// Both hooks are side effects only. Neither can grant or deny authentication.
extern "C" __attribute__((visibility("default")))
int pam_sm_authenticate(pam_handle_t *pam, int flags, int argc, const char **argv)
{
    try { prepare(pam, flags, argc, argv); }
    catch (...) { pam_syslog(pam, LOG_WARNING, "Kesame preparation failed"); }
    return PAM_IGNORE;
}

extern "C" __attribute__((visibility("default")))
int pam_sm_setcred(pam_handle_t *pam, int flags, int argc, const char **argv)
{
    try { refresh(pam, flags, argc, argv); }
    catch (...) { pam_syslog(pam, LOG_WARNING, "Kesame refresh failed"); }
    return PAM_IGNORE;
}
