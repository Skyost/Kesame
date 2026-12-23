# SPDX-License-Identifier: GPL-3.0-only
"""Run installer logic against fixture paths and fake package managers only."""
import hashlib
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class Scripts(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=Path.cwd(), prefix="test scripts ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.bin = self.root / "bin"
        self.bin.mkdir()
        (self.root / "scripts").mkdir()
        self.vendor = self.root / "vendor-module"
        (self.root / "src").mkdir()
        (self.root / "src/kesame.py").write_text("pass\n")
        (self.root / "src/kwallet.conf").write_bytes((ROOT / "src/kwallet.conf").read_bytes())
        (self.root / "CMakeLists.txt").touch()
        self.log = self.root / "trace"
        self.log.touch()
        self.env = dict(os.environ, PATH=f"{self.bin}:/usr/bin:/bin", TMPDIR=str(self.root), XDG_CACHE_HOME=str(self.root),
                        TRACE=str(self.log), FIXTURE=str(self.root))
        self.env.pop("KESAME_KWALLET_SOURCE_DIR", None)
        for name in ("install", "update", "uninstall", "kwallet"):
            source = (ROOT / f"scripts/{name}.sh").read_text()
            source = source.replace("source /etc/os-release", 'ID="$TEST_OS"; VERSION_ID=45')
            source = source.replace("$(uname -m)", "x86_64")
            source = source.replace("/usr/lib64/security/pam_kwallet5.so", '"$FIXTURE/vendor-module"')
            source = source.replace("/usr/bin/kesame", '"$FIXTURE/bin/kesame"')
            source = source.replace("/usr/share/kesame/private-backend", '"$FIXTURE/private-backend"')
            source = source.replace("/usr/share/kesame/version", '"$FIXTURE/version"')
            (self.root / f"scripts/{name}.sh").write_text(source)
        self.stub("sudo", 'echo "$*" >> "$TRACE"; exit "${SUDO_RC:-0}"')
        self.stub("kesame", 'echo "$*" >> "$TRACE"')
        self.stub("rpm", '''case "$*" in
-qf*) echo "${VENDOR_PACKAGE-pam-kwallet 6.8.4-1.fc45 x86_64}" ;;
*-qpl*) echo "$FIXTURE/private-backend" ;;
*-qp*) echo kesame-2 ;;
*--qf*) [[ -n "${INSTALLED:-}" ]] || exit 1; echo "$INSTALLED" ;;
esac''')
        for cmd in ("pacman", "ctest", "cmake"):
            self.stub(cmd, "exit 0")
        self.stub("dpkg-query", "echo installed")
        self.stub("dpkg-architecture", "echo x86_64-linux-gnu")
        self.stub("cpack", 'touch "${!#}/kesame-1.${KIND}"')
        self.stub("makepkg", "touch kesame-1.pkg.tar.zst")
        self.stub("curl", '''if [[ "${!#}" = *.sha256 ]]; then cat "$FIXTURE/checksum"
else cp "$FIXTURE/fixture.tar.gz" "${!#}"; fi''')
        (self.root / "packaging").mkdir()
        (self.root / "packaging/arch").mkdir()
        for file in ("PKGBUILD", "kesame.install"):
            (self.root / "packaging/arch" / file).touch()
        (self.root / "build-package").mkdir()
        (self.root / "build-package/version").write_text("0.1.0\n")

    def stub(self, name, script):
        path = self.bin / name
        path.write_text("#!/usr/bin/bash\nset -eu\n" + script + "\n")
        path.chmod(0o700)

    def invoke(self, script, *args, distro="fedora", success=True, **extra):
        self.log.write_text("")
        kind = "rpm" if distro == "fedora" else "deb"
        result = subprocess.run(["bash", self.root / f"scripts/{script}.sh", *args],
            env=dict(self.env, TEST_OS=distro, KIND=kind, **extra), cwd=self.root,
            capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=15)
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        return self.log.read_text()

    def test_native_managers(self):
        for distro, install, remove in (("fedora", "dnf install", "dnf remove --no-autoremove"),
                ("debian", "apt-get install", "apt-get remove"),
                ("ubuntu", "apt-get install", "apt-get remove"),
                ("arch", "pacman -U", "pacman -R")):
            with self.subTest(distro=distro):
                events = self.invoke("install", distro=distro)
                self.assertIn(install, events)
                self.assertIn("kesame enable ", events)
                events = self.invoke("uninstall", distro=distro)
                self.assertLess(events.index("kesame disable"), events.index(remove))

    def test_private_wallet_upgrade(self):
        (self.root / "private-backend").touch()
        self.vendor.write_bytes(b"affected")
        self.stub("cmake", 'if [[ $1 = -S ]]; then echo "$*" >> "$TRACE"; fi')
        events = self.invoke("install", "--upgrade", KESAME_KWALLET_SOURCE_DIR="/example/kwallet-pam")
        self.assertIn("-DKESAME_KWALLET_SOURCE_DIR=/example/kwallet-pam", events)
        self.assertIn("-DKESAME_SANDBOX_TEST=ON", events)
        self.assertIn("dnf install", events)
        self.assertNotIn("kesame enable", events)
        self.vendor.write_bytes(b"new vendor")
        for version in ("6.8.4-2.fc45", "6.8.5-1.fc45", "6.8.10-3.fc45.1"):
            with self.subTest(version=version):
                events = self.invoke("install", "--upgrade", KESAME_KWALLET_SOURCE_DIR="/example/kwallet-pam",
                                     VENDOR_PACKAGE=f"pam-kwallet {version} x86_64")
                self.assertIn("-DKESAME_SANDBOX_TEST=ON", events)
                self.assertIn("-DKESAME_KWALLET_SOURCE_DIR=/example/kwallet-pam", events)

    def test_incompatible_wallet_before_install(self):
        self.vendor.write_bytes(b"new vendor")
        for package in ("pam-kwallet 6.8.3-1.fc45 x86_64", "pam-kwallet 6.8.80-1.fc45 x86_64",
                        "pam-kwallet 6.9.0-1.fc45 x86_64", "pam-kwallet 6.8.5-1.fc45 aarch64",
                        "other 6.8.5-1.fc45 x86_64", ""):
            with self.subTest(package=package):
                self.assertEqual(self.invoke("install", "--upgrade", success=False, VENDOR_PACKAGE=package), "")

    def test_bad_kde_download_stops_before_install(self):
        self.vendor.write_bytes(b"affected")
        (self.root / "fixture.tar.gz").write_bytes(b"wrong download")
        self.assertEqual(self.invoke("install", "--upgrade", success=False), "")

    def test_same_version_is_reinstalled(self):
        self.assertIn("dnf reinstall", self.invoke("install", "--upgrade", INSTALLED="kesame-2"))
        self.assertIn("dnf install", self.invoke("install", "--upgrade", INSTALLED="kesame-1"))
        self.assertIn("apt-get install --reinstall", self.invoke("install", "--upgrade", distro="debian"))

    def test_no_activation(self):
        for mode in ("--no-enable", "--upgrade", "--build-only", "--dry-run"):
            self.assertNotIn("enable", self.invoke("install", mode))
        self.assertEqual(self.invoke("install", "--build-only"), "")
        self.assertEqual(self.invoke("install", "--dry-run"), "")
        self.assertEqual(self.invoke("install", distro="unknown", success=False), "")

    def test_failures_stop_before_next_stage(self):
        self.assertNotIn("enable", self.invoke("install", SUDO_RC="1", success=False))
        self.assertNotIn("remove", self.invoke("uninstall", SUDO_RC="1", success=False))
        self.stub("ctest", "exit 1")
        self.assertEqual(self.invoke("install", success=False), "")

    def test_download(self):
        source = self.root / "fixture.tar.gz"
        (self.root / "VERSION").write_text("0.2.0\n")
        entry = self.root / "fake"
        entry.write_text('echo "install $*" >> "$TRACE"\n')
        with tarfile.open(source, "w:gz") as archive:
            archive.add(entry, arcname="kesame/scripts/install.sh")
            archive.add(self.root / "VERSION", arcname="kesame/VERSION")
        checksum = self.root / "checksum"
        checksum.write_text("0"*64)
        self.assertEqual(self.invoke("update", "--install", success=False), "")
        checksum.write_text(hashlib.sha256(source.read_bytes()).hexdigest())
        self.assertEqual(self.invoke("update", "--install").strip(), "install")
        (self.root / "version").write_text("0.1.0\n")
        self.assertEqual(self.invoke("update").strip(), "install --upgrade")
        (self.root / "version").write_text("0.2.0\n")
        self.assertEqual(self.invoke("update"), "")
        self.assertEqual(self.invoke("update", "--force").strip(), "install --upgrade")
        (self.root / "version").write_text("0.3.0\n")
        self.assertEqual(self.invoke("update"), "")
        self.assertEqual(self.invoke("update", "--force"), "")


if __name__ == "__main__":
    unittest.main()
