# SPDX-License-Identifier: GPL-3.0-only
"""Refresh a stale KWallet compatibility service outside the locker process."""
import os
from pathlib import Path
import re
import stat
import subprocess
import time


PROXY = "org.kde.kwalletd6"
SECRETS = "org.freedesktop.secrets"
BUS = ("busctl", "--user", "--auto-start=no", "--timeout=1s")
SYSTEMD = ("systemctl", "--user")


def query(*args):
    try:
        return subprocess.check_output(args, stderr=subprocess.DEVNULL, text=True, timeout=2).strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def owner(name):
    # Asking the bus itself never activates a missing daemon.
    result = query(*BUS, "call", "org.freedesktop.DBus", "/org/freedesktop/DBus",
                   "org.freedesktop.DBus", "GetConnectionUnixProcessID", "s", name)
    return result[2:] if re.fullmatch(r"u [1-9][0-9]*", result) else None


def started(pid, binary):
    proc = Path("/proc") / pid
    if proc.stat().st_uid != os.getuid() or not (proc / "exe").samefile("/usr/bin/" + binary):
        return None
    # Field 22, after the parenthesized comm (which may contain spaces).
    return int((proc / "stat").read_text().rsplit(")", 1)[1].split()[19])


def pam_start(pid):
    try:
        start = started(pid, "ksecretd")
        if start and Path(f"/proc/{pid}/cmdline").read_bytes().split(b"\0")[1:2] == [b"--pam-login"]:
            return start
    except OSError:
        # The previous owner can disappear between the bus and procfs reads.
        pass
    return None


def ready():
    return query(*BUS, "get-property", SECRETS, "/org/freedesktop/secrets/collection/kdewallet",
                 "org.freedesktop.Secret.Collection", "Locked") == "b false"


def reconnect():
    proxy = owner(PROXY)
    if not proxy or not (before := started(proxy, "kwalletd6")):
        return
    unit = query(*SYSTEMD, "whoami", proxy)
    if not re.fullmatch(r"dbus-:1\.\d+-org\.kde\.kwalletd[56]@\d+\.service", unit):
        return

    # PAM binds the socket before ksecretd takes the bus name. An early
    # kwalletd6 can keep its old libsecret connection across that handover.
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        secret = owner(SECRETS)
        if secret and (after := pam_start(secret)):
            if before >= after:
                return
            if ready():
                if (owner(SECRETS) == secret and owner(PROXY) == proxy
                        and query(*SYSTEMD, "show", "-p", "MainPID", "--value", unit) == proxy):
                    subprocess.run([*SYSTEMD, "try-restart", unit], check=True, timeout=4)
                    print("Kesame requested reconnection of the early KWallet service")
                return
        time.sleep(0.1)


def attempted(runtime, session):
    if not re.fullmatch(r"[a-zA-Z0-9_.-]{1,79}", session):
        return False
    try:
        marker = (runtime / f"kesame-{session}.once").lstat()
    except OSError:
        return False
    return (stat.S_ISREG(marker.st_mode) and marker.st_uid == os.getuid()
            and marker.st_size == 0 and not marker.st_mode & 0o077
            and 0 <= time.time() - marker.st_mtime < 30)


if __name__ == "__main__":
    try:
        if os.getuid() and attempted(Path(f"/run/user/{os.getuid()}"), os.getenv("XDG_SESSION_ID", "")):
            reconnect()
    except OSError:
        # A missing marker or a daemon exiting mid-check needs no recovery.
        pass
