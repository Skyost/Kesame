# SPDX-License-Identifier: GPL-3.0-only
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
import reconnect as r


class Reconnect(unittest.TestCase):
    def setUp(self):
        self.unit = "dbus-:1.2-org.kde.kwalletd6@0.service"
        self.proxy = self.main_pid = "123"
        self.secret = "456"
        self.locked = False

        def query(*args):
            if args[:2] == r.SYSTEMD:
                if args[2] == "whoami":
                    return self.unit
                self.assertEqual(args[2:], ("show", "-p", "MainPID", "--value", self.unit))
                return self.main_pid
            self.assertEqual(args[:len(r.BUS)], r.BUS)
            if args[-1] == "Locked":
                return "b true" if self.locked else "b false"
            self.assertEqual(args[-3:-1], ("GetConnectionUnixProcessID", "s"))
            pid = {r.PROXY: self.proxy, r.SECRETS: self.secret}[args[-1]]
            return f"u {pid}" if pid else ""

        def mock(obj, name, **kwargs):
            patcher = patch.object(obj, name, **kwargs)
            self.addCleanup(patcher.stop)
            return patcher.start()

        mock(r, "query", side_effect=query)
        mock(r, "started", return_value=100)
        self.pam = mock(r, "pam_start", return_value=200)
        self.sleep = mock(r.time, "sleep")
        mock(r.time, "monotonic", side_effect=[0, 0, 1, 2, 7])
        self.run = mock(r.subprocess, "run")

    def test_wait_for_takeover_and_unlock(self):
        self.pam.side_effect = [None, 200, 200]
        self.locked = True
        self.sleep.side_effect = lambda _: setattr(self, "locked", self.pam.call_count < 2)
        r.reconnect()
        self.assertEqual(self.pam.call_count, 3)
        self.run.assert_called_once_with(["systemctl", "--user", "try-restart", self.unit],
                                         check=True, timeout=4)

    def test_no_proxy_does_not_activate_one(self):
        self.proxy = None
        r.reconnect()
        self.run.assert_not_called()
        self.pam.assert_not_called()

    def test_new_proxy_is_untouched(self):
        self.pam.return_value = 90
        r.reconnect()
        self.run.assert_not_called()

    def test_locked_wallet_times_out(self):
        self.locked = True
        r.reconnect()
        self.run.assert_not_called()

    def test_other_service(self):
        self.unit = "plasma-kwin_wayland.service"
        r.reconnect()
        self.run.assert_not_called()

    def test_changed_process(self):
        self.main_pid = "789"
        r.reconnect()
        self.run.assert_not_called()

    def test_proxy_replaced_while_waiting(self):
        self.pam.side_effect = [None, 200]
        self.sleep.side_effect = lambda _: setattr(self, "proxy", "789")
        r.reconnect()
        self.run.assert_not_called()

    def test_only_recent_marker_for_current_session(self):
        with tempfile.TemporaryDirectory() as name:
            runtime = Path(name)
            marker = runtime / "kesame-1.once"
            marker.touch(mode=0o600)
            self.assertTrue(r.attempted(runtime, "1"))
            self.assertFalse(r.attempted(runtime, "2"))
            self.assertFalse(r.attempted(runtime, ""))
            (runtime / "kesame-3.once").symlink_to(marker)
            self.assertFalse(r.attempted(runtime, "3"))
            os.utime(marker, (0, 0))
            self.assertFalse(r.attempted(runtime, "1"))


if __name__ == "__main__":
    unittest.main()
