# SPDX-License-Identifier: GPL-3.0-only
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
import kesame as k

BASE = (b"# Local rules\nauth    substack password-auth\nauth include postlogin\n"
        b"account required pam_nologin.so\nsession include postlogin\n")


class Management(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(directory.cleanup)
        self.directory = Path(directory.name)
        self.path = self.directory / "kde"
        self.path.write_bytes(BASE)
        self.path.chmod(0o640)
        (self.directory / "postlogin").write_text("session optional pam_umask.so\n")
        (self.directory / "password-auth").write_text("\n".join(k.PROFILES["fedora"]["password-auth"]) + "\n")

    def change(self, uid):
        return k.update(self.path, uid, os.getuid())

    def profile(self, name):
        for file, rules in k.PROFILES[name].items():
            (self.directory / file).write_text("\n".join(rules) + "\n")

    def test_debian_and_ubuntu(self):
        for capability in (False, True):
            self.profile("debian")
            if capability:
                auth = self.directory / "common-auth"
                auth.write_text(auth.read_text() + "auth optional pam_cap.so\n")
            original = self.path.read_bytes()
            self.assertTrue(self.change(1000))
            self.assertEqual(self.path.read_bytes().count(b"pam_kwallet5.so"), 1)
            self.change(None)
            self.assertEqual(self.path.read_bytes(), original)
        (self.directory / "common-session").write_text("auth sufficient pam_permit.so\n")
        with self.assertRaises(k.Error):
            self.change(1000)

    def test_vendor_override(self):
        self.profile("arch")
        vendor = self.directory / "vendor"
        self.path.rename(vendor)
        original = vendor.read_bytes()
        with patch.object(k, "TARGET", self.path), patch.object(k, "VENDOR", vendor):
            self.assertFalse(self.change(None))
            self.assertTrue(self.change(1000))
            self.assertFalse(self.change(1000))
            self.assertEqual(vendor.read_bytes(), original)
            vendor.write_bytes(original + b"auth required pam_deny.so\n")
            with self.assertRaises(k.Error):
                self.change(1000)
            self.assertTrue(self.change(None))
            self.assertFalse(self.path.exists())
            vendor.write_bytes(original)
            self.change(1000)
            self.path.write_bytes(self.path.read_bytes() + b"# local changes\n")
            self.change(None)
            self.assertIn(b"# local changes", self.path.read_bytes())
            self.assertNotIn(b"pam_kesame.so", self.path.read_bytes())

    def test_disable_without_vendor_profile(self):
        self.profile("arch")
        vendor = self.directory / "vendor"
        self.path.rename(vendor)
        original = vendor.read_bytes()
        with patch.object(k, "TARGET", self.path), patch.object(k, "VENDOR", vendor):
            self.change(1000)
            vendor.unlink()
            self.assertTrue(self.change(None))
            self.assertEqual(self.path.read_bytes(), k.override(original))
            self.assertFalse(self.change(None))

    def test_rule_must_be_last(self):
        self.change(1000)
        data = self.path.read_bytes()
        start = data.index(k.START)
        self.path.write_bytes(data[start:] + data[:start])
        with self.assertRaises(k.Error):
            self.change(1000)
        self.assertTrue(self.change(None))
        self.assertEqual(self.path.read_bytes(), BASE)

    def test_round_trip(self):
        self.assertTrue(self.change(1000))
        self.assertFalse(self.change(1000))
        self.assertIn(b"-auth optional pam_kesame.so uid=1000\n", self.path.read_bytes())
        self.assertEqual(self.path.stat().st_mode & 0o777, 0o640)
        self.assertTrue(self.change(None))
        self.assertFalse(self.change(None))
        self.assertEqual(self.path.read_bytes(), BASE)

    def test_keep_local_changes_on_uninstall(self):
        self.change(1000)
        extra = b"# updated independently\n"
        self.path.write_bytes(self.path.read_bytes() + extra)
        self.change(None)
        self.assertEqual(self.path.read_bytes(), BASE + extra)

    def test_wrong_owner_and_unsafe_permissions(self):
        with self.assertRaises(k.Error):
            k.update(self.path, 1000, os.getuid() + 1)
        self.path.chmod(0o666)
        with self.assertRaises(k.Error):
            self.change(1000)

    def test_uid(self):
        with self.assertRaises(k.Error):
            self.change(0)
        self.change(1001)
        with self.assertRaises(k.Error):
            self.change(1000)

    def test_drift(self):
        for name in ("kde", "postlogin", "password-auth"):
            target = self.directory / name
            old = target.read_bytes()
            target.write_bytes(old + b"auth required pam_deny.so\n")
            with self.assertRaises(k.Error):
                self.change(1000)
            target.write_bytes(old)
        self.path.with_suffix(".rpmnew").touch()
        with self.assertRaises(k.Error):
            self.change(1000)

    def test_locker_moved_since_build(self):
        libexec = self.directory / "libexec"
        libexec.mkdir()
        (libexec / "kscreenlocker_greet").touch()
        pam_dir = self.directory / "security"
        (libexec / "kscreenlocker_worker").touch()
        self.assertEqual(k.find_locker(pam_dir), libexec / "kscreenlocker_worker")
        with patch.object(k, "PAM_DIR", pam_dir), patch.object(k, "LOCKER", libexec / "kscreenlocker_greet"):
            with self.assertRaisesRegex(k.Error, "Rebuild"):
                k.check_runtime()

    def test_backend_compatibility(self):
        module = self.directory / "pam_kwallet5.so"
        module.write_bytes(b"vendor")
        with patch.object(k, "DATA", self.directory), patch.object(k, "PAM_DIR", self.directory), \
                patch.object(k, "find_locker", return_value=k.LOCKER), patch.object(k, "RUNTIME", ()), \
                patch.object(k, "owner_check"), patch.object(k, "DAEMONS", (module,)):
            unsafe = self.directory / "unsafe-backend"
            unsafe.touch()
            with self.assertRaisesRegex(k.Error, "hang"):
                k.check_runtime()
            unsafe.unlink()
            manifest = self.directory / "private-backend"
            manifest.write_text("/example/private.so\nold-digest\n")
            with self.assertRaisesRegex(k.Error, "Rebuild"):
                k.check_runtime()
            private = self.directory.parent / "kesame"
            manifest.write_text(f"{private}/pam_kwallet5.so\n")
            with patch.object(k.subprocess, "run") as checker:
                checker.return_value.returncode = 0
                k.check_runtime()
                checker.assert_called_once_with([private / "check-kwallet"], check=False)
                module.write_bytes(b"updated vendor")
                k.check_runtime()
                checker.return_value.returncode = 1
                with self.assertRaisesRegex(k.Error, "Unsupported KDE Wallet"):
                    k.check_runtime()

    def test_malformed_block(self):
        self.path.write_bytes(BASE + k.START)
        with self.assertRaises(k.Error):
            self.change(None)

    def test_no_symlinks(self):
        self.path.rename(self.directory / "real")
        self.path.symlink_to("real")
        with self.assertRaises(k.Error):
            self.change(1000)

    def test_atomic_failure(self):
        with patch.object(k.os, "replace", side_effect=OSError("test")):
            with self.assertRaises(OSError):
                self.change(1000)
        self.assertEqual(self.path.read_bytes(), BASE)
        self.assertEqual(list(self.directory.glob(".kesame-*")), [])


if __name__ == "__main__":
    unittest.main()
