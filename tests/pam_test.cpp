// SPDX-License-Identifier: GPL-3.0-only
// A test application for Linux-PAM's private configuration directory.
// The only possible response is a fixed, public, disposable test string.
#include <security/pam_appl.h>
#ifdef KESAME_TEST_QT_DBUS
#include <QCoreApplication>
#include <QDBusConnection>
#endif
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
static int prompts = 0;
static bool fail = false;
static int fixture(int count, const pam_message **messages, pam_response **responses, void *)
{
    if (count != 1 || messages[0]->msg_style != PAM_PROMPT_ECHO_OFF) return PAM_CONV_ERR;
    *responses = static_cast<pam_response *>(calloc(1, sizeof(pam_response)));
    if (!*responses) return PAM_BUF_ERR;
    (*responses)[0].resp = strdup(fail ? "incorrect-test-value" : "kesame-disposable-test-only");
    ++prompts;
    return PAM_SUCCESS;
}
int main(int argc, char **argv)
{
    if (argc != 3 || getuid() == 0) return 2;
    const std::string action = argv[1], module = argv[2];
    if (action != "refuse" && (!fs::exists("/kesame-fixture") || module != "/test.so")) return 2;
#ifdef KESAME_TEST_QT_DBUS
    // KScreenLocker's worker already has a live Qt D-Bus thread when it
    // enters PAM. A single-threaded driver misses hangs in forked children.
    if (!fs::exists("/kesame-fixture") || module != "/test.so") return 2;
    QCoreApplication app(argc, argv);
    if (!QDBusConnection::sessionBus().isConnected()) return 3;
#endif
    auto directory = fs::current_path() / ("pam-test-" + std::to_string(getpid()));
    if (!fs::create_directory(directory)) return 2;
    fail = action == "fail";
    const std::string service = action == "other" ? "unrelated" : "kde";
    std::ofstream config(directory / service);
    const bool sandbox = action != "refuse";
    if (sandbox) {
        std::ofstream(directory / "password-auth")
            << "auth sufficient pam_unix.so nodelay\nauth required pam_deny.so\n";
        config << "auth substack password-auth\n";
    } else {
        config << "auth required pam_permit.so\n";
    }
    config << "-auth optional " << module << " uid=" << getuid() << "\n";
    config.close();
    if (!config) return 2;
    struct pam_conv conv{fixture, nullptr};
    pam_handle_t *pam = nullptr;
    int rc = pam_start_confdir(service.c_str(), "fixture", &conv, directory.c_str(), &pam);
    fs::remove(directory / service);
    if (sandbox) fs::remove(directory / "password-auth");
    fs::remove(directory);
    if (rc != PAM_SUCCESS) return 3;
    rc = pam_authenticate(pam, 0);
    if (rc == PAM_SUCCESS && action != "cancel") {
        rc = pam_setcred(pam, action == "login" ? PAM_ESTABLISH_CRED : PAM_REFRESH_CRED);
    }
    const bool started = pam_getenv(pam, "PAM_KWALLET5_LOGIN") != nullptr;
    pam_end(pam, rc);
    std::cout << action << " pam=" << rc << " fixture-prompts=" << prompts
              << " startup=" << started << std::endl;
    if ((fail && rc != PAM_AUTH_ERR) || (!fail && rc != PAM_SUCCESS)) return 4;
    if ((action == "open") != started) return 5;
    if (prompts != (sandbox ? 1 : 0)) return 6;
    return 0;
}
