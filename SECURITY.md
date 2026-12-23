# Security model

Kesame has not had an independent security review.
An error in a PAM extension can disrupt screen unlocking even if the PAM rule
is optional. Test with disposable accounts and a working recovery console.

## Trust boundary

The normal password service authenticates the user. The
[KScreenLocker worker](https://github.com/KDE/kscreenlocker/blob/v6.8.4/greeter/worker/main.cpp)
calls `pam_setcred(PAM_REFRESH_CRED)` on success. A refresh is a signal from
this trusted caller. It cannot prove authentication in arbitrary PAM clients.
[Earlier Plasma 6 versions](https://github.com/KDE/kscreenlocker/blob/v6.6.4/greeter/pamauthenticator.cpp)
perform the refresh in the greeter process. The build records the exact
executable path detected on the target distribution.

Kesame checks the worker executable, service, effective identity, selected
account, active local autologin session, PAM layout and standard paths.
KWin can start the locker before it exports `WAYLAND_DISPLAY`. If that variable
is absent, Kesame requires exactly one `wayland-N` socket in the private runtime
directory and an exclusive lock on its matching `.lock` file. Both must belong
to the account. Kesame never forwards the locker's private `WAYLAND_SOCKET`.
The checks run again before wallet startup. Neither hook can return an
authentication success or a denial. Both return `PAM_IGNORE`.

KDE’s [pam_kwallet5.so](https://github.com/KDE/kwallet-pam/blob/v6.8.4/pam_kwallet.c)
performs its normal authentication preparation during the password phase.
It can hold authentication material in the PAM transaction before the final
authentication result. Kesame never reads the password, replaces the PAM
conversation, handles keyboard input, or implements key derivation.
Only the KDE session hook is invoked at refresh. No system PAM session
is opened a second time.

KDE transports wallet material over its own channel. Kesame sends only an
allowlist of desktop environment and language settings to KDE's per-user startup socket.
It checks the path, file type and peer UID. These checks do not isolate
mutually hostile processes that already run as the same user. The
[KDE daemon](https://github.com/KDE/kwallet/blob/v6.33.0/src/runtime/ksecretd/main.cpp)
can replace a previously activated daemon. Existing clients may need to
reconnect. The wallet startup request is asynchronous. Kesame does not
verify or promise successful decryption.

## Early KWallet clients

On systems with separate `ksecretd` and `kwalletd6` processes, the
[KWallet client service](https://github.com/KDE/kwallet/blob/v6.33.0/src/runtime/kwalletd/secretserviceclient.cpp)
can retain a stale connection when the Secret Service owner changes.
The [systemd path unit](https://www.freedesktop.org/software/systemd/man/latest/systemd.path.html)
watches the PAM startup socket. A separate, unprivileged helper checks for
a recent Kesame marker in the current session. It waits briefly for a
`ksecretd --pam-login` owner and reads the `Locked` property of `kdewallet`.
It does not read wallet entries or request an unlock.

The helper only requests a restart for an older `kwalletd6` in a recognized
D-Bus activation unit. It checks both process identities, start times,
bus ownership and the unit's main PID. This can briefly interrupt existing
clients. Missing services, other launch methods and locked wallets are
left alone. The helper runs independently of PAM and KScreenLocker.

## Qt D-Bus and forked children

A successful refresh is synchronous in KScreenLocker. Even a PAM module
that returns `PAM_IGNORE` can prevent the screen from unlocking if it
never returns. On Fedora 45 the stock pam-kwallet 6.8.4-1 x86_64 module
calls `exit()` in forked children. This runs the parent's Qt D-Bus shutdown
handlers in a child that has no D-Bus thread. The child can wait indefinitely
while its parent is blocked in `waitpid()`.

On Fedora 45 x86_64 the installer queries RPM for the owner of the vendor
module and applies the [package policy](src/kwallet.conf). Before installation,
a test checks the package metadata embedded in the installed ELF file. PAM
and `kesame status` use the same compiled check. It requires a trusted regular
file, a Fedora 45 x86_64 pam-kwallet RPM within the [allowed range](INSTALL.md#fedora-45)
and an executable, root-owned `ksecretd`. PAM reads the metadata without
loading the vendor module or starting an external command. Missing or
unsupported metadata disables wallet startup through Kesame.

The version check bounds compatibility. It cannot authenticate the RPM or
prove that every future update works. The installer verifies the KDE 6.8.4
source archive against a pinned digest and builds a private copy of KDE's
module. The only source change is to call `_exit()` in forked children,
preserving their exit status. CMake verifies the original and patched source
digests. Other PAM clients keep using Fedora's module. Fixes delivered in
Fedora updates do not automatically reach the private copy.

## Limitations

- This does not prevent automatic login, enforce startup locking or provide
  disk encryption. It cannot stop another program from asking for a wallet
  before the first unlock. A blank-password wallet remains unsafe.
- A compromised session, an attacker able to change local files offline,
  a malicious PAM module or a compromised account is outside the threat model.
- A password change, unsupported backend, early wallet prompt, KDE update,
  missing desktop environment or failed daemon replacement can leave the
  wallet closed. Manual opening remains possible. An already open wallet
  is not protected retroactively. A session marker is only a duplicate guard.
- Kesame relies on the Linux-PAM module interface and the current behavior of
  KDE's PAM module and startup socket. Future releases can break compatibility.
  Review distro changes and test upgrades before production use.

## Release downloads

The one-line installer runs code from Skyost/Kesame as the desktop user.
Review the release before use. The installer and updater check a SHA-256 digest
hosted alongside the archive. They rely on HTTPS and the repository owner.
There is no independent signing key. Build locally from reviewed sources
when you need to audit the code before installation.

## SELinux and reports

Leave SELinux enforcing. The sandbox test starts a private
D-Bus daemon without service activation and shares only that socket with
the disposable environment. Its PAM driver initializes Qt D-Bus before
authentication, as the screen locker does. A timeout is a test failure.

Report security problems privately to the project maintainer. Never include
passwords, wallet files, environment dumps or raw session logs in public reports.
