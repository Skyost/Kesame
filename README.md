# Kesame

Kesame is an experimental, independent PAM module for the first password unlock
of a Plasma session started with automatic login and **Lock on startup**.
It lets Plasma start loading while the screen is locked. The existing KDE
Wallet PAM module handles the password. Kesame coordinates when KDE starts
the wallet.

> [!NOTE]
> Read [SECURITY.md](SECURITY.md) before installing and enabling it.
> On Fedora 45 x86_64 the installer [builds a private copy of KDE’s module](INSTALL.md#fedora-45)
> to prevent KScreenLocker from hanging. This checkout accepts Fedora rebuilds
> and stable pam-kwallet 6.8 updates from 6.8.4 through 6.8.79.

## How it works

1. Plasma Login Manager or SDDM starts an automatic session. Kesame does nothing at login.
2. On the first eligible screen unlock, KDE authenticates the user. When
   KScreenLocker reports success to PAM, Kesame requests wallet startup.
3. If an application started `kwalletd6` before KDE's PAM daemon took over,
   a systemd user service checks for an open wallet. It can restart the early
   D-Bus service so clients such as KRDC reconnect to the new daemon.
4. Later unlocks in that logind session leave the wallet alone. A manual wallet
   lock stays in effect. KDE's own idle and application-close settings still apply.

The trigger is successful password authentication. Startup can begin **before**
the lock screen finishes disappearing. A failure to start the wallet does not
change the result of the screen authentication. Applications that ask for
secrets during startup may show their own prompts or need a retry.

## Prerequisites

- Use a [compatible distribution](INSTALL.md#compatibility) with the default
  local-password KDE PAM layout, Plasma Login Manager automatic login, and an active local
  Wayland session. The initial target is KScreenLocker and pam-kwallet 6.8.4 with KWallet 6.33.
- One local desktop account with an existing password-protected, classic
  `kdewallet` using the **same nonempty password** as the account. Configure
  this separately in KDE Wallet Manager after making a backup. Kesame cannot
  secure a wallet that already opens with a blank password.
- Standard home, data and runtime paths. Root, remote sessions, GPG wallets,
  fingerprint-only unlock, smart cards, custom authentication stacks and
  concurrent graphical sessions are outside the supported configuration.

## Installation

Run this command as your desktop user in Bash to install the latest release.

```bash
(set -o pipefail; curl -fsSL https://github.com/Skyost/Kesame/releases/latest/download/install.sh | bash)
```

| Task | Command |
| --- | --- |
| Check configuration | `kesame status` |
| Update from the latest release | `kesame-update` |
| Rebuild after a major Plasma update | `kesame-update --force` |
| Disable without removing | `sudo kesame disable` |

See [installation and distribution support](INSTALL.md) for build-only mode,
native packages and experimental Debian, Ubuntu and Arch Linux support.

## Updates and troubleshooting

- A changed authentication stack, an unexpected worker, a different account or
  a pending `/etc/pam.d/kde.rpmnew` causes the module to abstain. Review vendor
  changes and rerun `kesame status`. Kesame never rewrites new system policies
  in the background. See the [RPM configuration file rules](https://rpm.org/docs/latest/manual/spec.html).
- To see why Kesame did nothing on an unlock, run `journalctl -b | grep Kesame`.
  Messages contain a fixed reason, without account names, paths or credentials.
- An empty `$XDG_RUNTIME_DIR/kesame-$XDG_SESSION_ID.once` marker records one
  startup **attempt**, not success. It contains no credentials. A fresh session
  gets its own ID. If the wallet remains locked, use KDE Wallet Manager and
  check the package versions. Do not retry by weakening the wallet password.
- A KDE update can change the PAM hooks or the environment handoff. Revalidate
  these in a VM before relying on a new release. No KDE binaries are patched.
