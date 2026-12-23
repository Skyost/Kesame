#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-3.0-only
"""Manage Kesame's single optional KDE PAM rule."""
import argparse
import fcntl
import hashlib
import os
from pathlib import Path
import pwd
import re
import stat
import subprocess
import sys
import tempfile

TARGET = Path("/etc/pam.d/kde")
VENDOR = Path("/usr/lib/pam.d/kde")
OVERRIDE = b"# Kesame vendor override v1\n"
HERE = Path(__file__).resolve().parent
DATA = HERE.parent / "share/kesame" if HERE.name == "bin" else HERE


def find_locker(pam_dir):
    """Find the executable that KScreenLocker uses now, in the same order as CMake."""
    dirs = (pam_dir.parent / "libexec", Path("/usr/libexec"), Path("/usr/lib"))
    return next((d / n for n in ("kscreenlocker_worker", "kscreenlocker_greet") for d in dirs
                 if (d / n).is_file()), None)


if (DATA / "paths").exists():
    PAM_DIR, LOCKER = map(Path, (DATA / "paths").read_text().splitlines())
else:
    # Read-only checks from a source checkout.
    import sysconfig
    multiarch = sysconfig.get_config_var("MULTIARCH") or ""
    libs = [Path("/usr/lib") / multiarch, Path("/usr/lib64"), Path("/usr/lib")]
    PAM_DIR = next((p / "security" for p in libs if (p / "security/pam_kwallet5.so").is_file()),
                   Path("/usr/lib64/security"))
    LOCKER = find_locker(PAM_DIR) or Path("/usr/libexec/kscreenlocker_worker")
PLUGIN = PAM_DIR / "pam_kesame.so"
RUNTIME = (PAM_DIR / "pam_kwallet5.so", LOCKER)
DAEMONS = (Path("/usr/bin/ksecretd"), Path("/usr/bin/kwalletd6"))
START = b"# BEGIN Kesame v1\n"
END = b"# END Kesame v1\n"
RULE = re.compile(rb"(?m)^" + re.escape(START) +
                  rb"-auth optional pam_kesame\.so uid=([1-9][0-9]*)\n" + re.escape(END))


def profiles():
    result = {}
    for line in (DATA / "layouts.conf").read_text().splitlines():
        if not line or line.startswith("#"):
            continue
        if line.startswith("["):
            current = result[line[1:-1]] = {}
            continue
        name, rule = line.split(" ", 1)
        rules = current.setdefault(name, [])
        if rule != "-":
            rules.append(rule)
    return result


PROFILES = profiles()


class Error(Exception):
    pass


def split(data):
    matches = list(RULE.finditer(data))
    if len(matches) > 1:
        raise Error("Duplicate Kesame blocks. Review the file manually.")
    clean = RULE.sub(b"", data)
    if any(token in clean for token in (b"pam_kesame", b"# BEGIN Kesame", b"# END Kesame")):
        raise Error("Unrecognized Kesame rule. Refusing to edit it.")
    return clean, int(matches[0][1]) if matches else None


def auth_lines(data):
    lines = []
    for line in data.decode().splitlines():
        fields = line.split()
        if not fields or fields[0].startswith("#"):
            continue
        if fields[0] in ("account", "password", "session", "-account", "-password", "-session"):
            continue
        if fields[0] not in ("auth", "-auth", "@include"):
            raise Error("Unexpected PAM syntax.")
        lines.append(" ".join(fields))
    return lines


def check_stack(path, data):
    for suffix in (".rpmnew", ".dpkg-dist", ".dpkg-new", ".pacnew"):
        if path.with_suffix(suffix).exists():
            raise Error(f"Review kde{suffix} before enabling Kesame.")
    if not data.endswith(b"\n") or b"\\\n" in data:
        raise Error("Unsupported KDE PAM syntax.")
    main = auth_lines(data)
    for profile, files in PROFILES.items():
        if main != files["kde"]:
            continue
        for name, expected in files.items():
            if name == "kde":
                continue
            contents = path.with_name(name).read_bytes()
            lines = auth_lines(contents)
            if name == "common-auth" and lines == expected + ["auth optional pam_cap.so"]:
                lines.pop()
            if b"\\\n" in contents or lines != expected:
                raise Error(f"Unsupported auth rules in {name}. No changes made.")
        return profile
    raise Error("Unsupported KDE PAM stack. No changes made.")


def check_position(data, uid):
    # The module only accepts its rule after every other auth rule.
    if auth_lines(data)[-1:] != [f"-auth optional pam_kesame.so uid={uid}"]:
        raise Error("Kesame's rule is not the last auth rule. Disable Kesame, then enable it again.")


def override(data):
    digest = hashlib.sha256(data).hexdigest().encode()
    return OVERRIDE + b"# Original " + digest + b"\n" + data


def pristine_override(data):
    return data.startswith(OVERRIDE) and data == override(data.split(b"\n", 2)[-1])


def source_path(path):
    if path == TARGET and not os.path.lexists(path):
        return VENDOR
    return path


def check_runtime():
    # The module only trusts the path recorded at build time. An older greeter
    # binary still exists after Plasma moves authentication to a worker.
    locker = find_locker(PAM_DIR)
    if locker and locker != LOCKER:
        raise Error(f"Plasma now authenticates with {locker}, but Kesame was built for {LOCKER}. "
                    "Rebuild it with kesame-update --force.")
    for binary in RUNTIME:
        owner_check(binary, 0)
    if (DATA / "unsafe-backend").exists():
        raise Error("This build is inactive because the KDE Wallet module can hang the screen locker.")
    manifest = DATA / "private-backend"
    if manifest.is_file():
        owner_check(manifest, 0)
        directory = PAM_DIR.parent / "kesame"
        if manifest.read_text().splitlines() != [str(directory / "pam_kwallet5.so")]:
            raise Error("Unexpected private build metadata. Rebuild with kesame-update --force.")
        checker = directory / "check-kwallet"
        owner_check(directory / "pam_kwallet5.so", 0)
        owner_check(checker, 0)
        if subprocess.run([checker], check=False).returncode:
            raise Error("Unsupported KDE Wallet package or unsafe files. Review the private build.")
        print("KDE Wallet integration: private 6.8.4 build with child exit fix.")
    if not any(d.is_file() for d in DAEMONS):
        raise Error("No Plasma 6 wallet daemon found.")


def transform(path, data, uid):
    clean, existing = split(data)
    if uid is None:
        if clean.startswith(OVERRIDE) and not pristine_override(clean):
            # Keep unrelated local edits and retire our override metadata.
            prefix = clean.split(b"\n", 2)
            if len(prefix) == 3 and re.fullmatch(rb"# Original [0-9a-f]{64}", prefix[1]):
                return prefix[2]
        return clean
    if not 0 < uid < 2**32 - 1:
        raise Error("Select a non-root desktop account.")
    if existing is not None and existing != uid:
        raise Error(f"Already enabled for UID {existing}. Disable it first.")
    check_stack(path, clean)
    if clean.startswith(OVERRIDE) and auth_lines(VENDOR.read_bytes()) != auth_lines(clean):
        raise Error("KDE vendor policy changed. Review the local override.")
    if existing == uid:
        check_position(data, uid)
        return data
    # Appending avoids changing the meaning of any existing relative PAM jumps.
    return clean + START + f"-auth optional pam_kesame.so uid={uid}\n".encode() + END


def owner_check(path, owner):
    st = path.lstat()
    if not stat.S_ISREG(st.st_mode) or st.st_uid != owner or st.st_mode & 0o022 or st.st_nlink != 1:
        raise Error(f"Unsafe owner, mode or file type for {path}")
    return st


def update(path, uid, owner=0):
    directory = os.open(path.parent, os.O_DIRECTORY | os.O_RDONLY)
    try:
        fcntl.flock(directory, fcntl.LOCK_EX)
        source = source_path(path)
        if source != path and uid is None:
            return False
        before = owner_check(source, owner)
        original = source.read_bytes()
        base = override(original) if source != path else original
        updated = transform(path, base, uid)
        # Without a vendor profile to fall back to, keep the local copy and only
        # remove our rule below. Deleting it would leave KDE without a policy.
        if uid is None and updated != original and pristine_override(updated) and VENDOR.is_file():
            if source.read_bytes() != original:
                raise Error("PAM configuration changed concurrently.")
            path.unlink()
            os.fsync(directory)
            return True
        if updated == original:
            return False
        with tempfile.NamedTemporaryFile(dir=path.parent, prefix=".kesame-", delete=False) as f:
            temporary = Path(f.name)
            try:
                f.write(updated)
                f.flush()
                os.fchown(f.fileno(), before.st_uid, before.st_gid)
                os.fchmod(f.fileno(), stat.S_IMODE(before.st_mode))
                for key in (os.listxattr(path) if path == source else ()):
                    value = os.getxattr(path, key)
                    if key not in os.listxattr(temporary) or os.getxattr(temporary, key) != value:
                        os.setxattr(temporary, key, value)
                os.fsync(f.fileno())
                now = owner_check(source, owner)
                if (now.st_ino, now.st_ctime_ns) != (before.st_ino, before.st_ctime_ns) or source.read_bytes() != original:
                    raise Error("PAM configuration changed concurrently.")
                if source == path:
                    os.replace(temporary, path)
                else:
                    # Never replace an override that appeared while we were working.
                    os.link(temporary, path)
                    temporary.unlink()
                os.fsync(directory)
            finally:
                temporary.unlink(missing_ok=True)
        return True
    finally:
        os.close(directory)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    sub.add_parser("status", help="check the local PAM configuration without changing it")
    sub.add_parser("enable", help="activate for one desktop account").add_argument("user")
    sub.add_parser("disable", help="remove only the managed block")
    args = parser.parse_args()
    if args.action == "status":
        path = source_path(TARGET)
        owner_check(path, 0)
        data = path.read_bytes()
        clean, uid = split(data)
        print("Rule:", f"enabled for UID {uid}" if uid is not None else "disabled")
        print("Module:", "present" if PLUGIN.exists() else "not installed")
        profile = check_stack(TARGET, clean)
        if uid is not None:
            check_position(data, uid)
        if clean.startswith(OVERRIDE) and auth_lines(VENDOR.read_bytes()) != auth_lines(clean):
            raise Error("KDE vendor policy changed. Review the local override.")
        check_runtime()
        if PLUGIN.exists():
            owner_check(PLUGIN, 0)
        if uid is not None and not PLUGIN.exists():
            raise Error("PAM rule present but module missing.")
        print(f"Recognized {profile} PAM layout and KDE components. Wallet state was not queried.")
        return
    if os.geteuid() != 0:
        raise Error("Only status is available without administrator privileges.")
    uid = None
    if args.action == "enable":
        check_runtime()
        owner_check(PLUGIN, 0)
        try:
            uid = pwd.getpwnam(args.user).pw_uid
        except KeyError:
            raise Error("Unknown desktop user.") from None
    changed = update(TARGET, uid)
    print("PAM configuration updated." if changed else "Already in the requested state.")


if __name__ == "__main__":
    try:
        main()
    except (Error, OSError, UnicodeError, ValueError) as error:
        print(f"kesame: {error}", file=sys.stderr)
        sys.exit(1)
