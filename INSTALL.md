# Installing Kesame

Kesame is experimental. Use a disposable Plasma 6 test system and read
[SECURITY.md](SECURITY.md) first.

## Latest GitHub release

This command downloads and runs the latest release installer.
Only use it if you trust the release. To inspect the code first, use the Git instructions instead.

```bash
(set -o pipefail; curl -fsSL https://github.com/Skyost/Kesame/releases/latest/download/install.sh | bash)
```

You need Bash, curl, GNU tar, gzip, coreutils, sudo and an
interactive terminal. Compilation and the default tests run locally.

## From Git

```sh
git clone https://github.com/Skyost/Kesame.git
cd Kesame
./scripts/install.sh
```

The script asks the native package manager to install missing prerequisites,
checks the PAM configuration, builds and tests the project, installs a native
package, then enables Kesame for the account running the script.

| Command from a checkout | Result |
| --- | --- |
| `./scripts/install.sh --dry-run` | Show the plan without changing the system |
| `./scripts/install.sh --build-only` | Build and test a native package using installed dependencies |
| `./scripts/install.sh --no-enable` | Install the package and leave activation unchanged |
| `./scripts/install.sh` | Build, install and enable for the current desktop user |
| `./scripts/update.sh` | Update the installed package from GitHub Releases |
| `./scripts/uninstall.sh` | Disable Kesame and remove the native package |

If activation fails, the package can still be installed. Run `kesame status`
to inspect the local layout. Only one account can be enabled at a time.
To enable separately, run `sudo kesame enable "$(id -un)"`. To deactivate
without uninstalling, run `sudo kesame disable`.

## Update and removal without a checkout

```sh
kesame-update
```

The updater compares the published numeric version with the installed version.
It skips equal or older versions and preserves the existing activation state.
If `kesame status` reports that Plasma now authenticates with another program,
run `kesame-update --force` to rebuild the same version for the current system.
To update from a Git branch instead, run `git pull --ff-only` in the checkout
and then `./scripts/install.sh --upgrade`.

```sh
kesame-uninstall
```

The uninstaller removes the managed rule before asking the package manager
to remove Kesame. Cancelling package removal leaves Kesame disabled. It leaves
the wallet, other PAM rules and the build tools alone. Start a fresh session
after changing the setup.

## Fedora 45

On Fedora 45 x86_64, `kesame-update` and `scripts/install.sh` select the
private KDE Wallet module for `pam-kwallet` releases from 6.8.4 up to, but
excluding, 6.8.80. This covers RPM rebuilds and patch releases in the 6.8
series. The upper bound reserves the prerelease range for separate testing.
The original hang was reproduced with 6.8.4-1.fc45. Later versions in the
range are accepted by policy and have not all been tested individually.

The installer downloads the [KDE 6.8.4 source archive](https://download.kde.org/stable/plasma/6.8.4/kwallet-pam-6.8.4.tar.xz),
checks its pinned SHA-256 digest and applies the child process exit fix.
For an offline build, set `KESAME_KWALLET_SOURCE_DIR` to an extracted,
unmodified kwallet-pam 6.8.4 source directory. CMake verifies the original
and corrected source files. A direct CMake build without the sources
refuses activation on this platform.

The private build requires libgcrypt and libelf development headers.
Before installation, a test with Qt 6 D-Bus, Bubblewrap and a disposable
wallet checks startup, reopening and repeated unlocks. A failing test stops
the installation. To run the same tests without installing a package, use
the following command with all build and test dependencies installed.

```bash
KESAME_SANDBOX_TEST=ON ./scripts/install.sh --build-only
```

The RPM installs its copy under `/usr/lib64/kesame`. Routine updates within
the range require no rebuild of Kesame. The private copy stays at the
reviewed 6.8.4 revision until Kesame updates its sources. If the installed
module lacks readable package metadata or falls outside the range, Kesame
skips wallet startup. Run `kesame status` and review compatibility before
replacing the private build.

## Compatibility

| Target | Package | Tested scope |
| --- | --- | --- |
| Fedora KDE, x86_64 | RPM via DNF | Local build, default tests and isolated wallet test |
| Debian 13+ with Plasma 6 | DEB via APT | Experimental. Multiarch paths and PAM fixtures |
| Ubuntu with Plasma 6, including Kubuntu 26.04 | DEB via APT | Experimental. Multiarch paths and PAM fixtures |
| Arch Linux, x86_64 | Native package via makepkg and pacman | Experimental. Vendor PAM profile and package manager simulation |

All targets require systemd-logind, an active local Wayland session,
automatic login via Plasma Login Manager or SDDM, startup locking and the
standard password-based KDE wallet. Use a nonempty wallet password matching
the account password. Older KDE Wallet daemons may fail to take over from an
already running instance. Verify this with a disposable wallet on the target
distribution before using real credentials.

Kesame only accepts the PAM layouts in `src/layouts.conf`. It rechecks the
authentication rules at runtime. Unsupported stacks stay disabled. On Debian
and Ubuntu the recognized KDE profile already prepares the wallet. Kesame
does not repeat that step. When KDE ships only a vendor file under
`/usr/lib/pam.d`, Kesame creates an override under `/etc/pam.d`. Disabling
removes an untouched override or keeps local edits and removes just Kesame's
block. Review changes to the vendor profile during system upgrades.
