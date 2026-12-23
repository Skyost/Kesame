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
The checks run again before wallet startup. Neither hook can return an
authentication success or a denial. Both return `PAM_IGNORE`.

The distribution's [pam_kwallet5.so](https://github.com/KDE/kwallet-pam/blob/v6.8.4/pam_kwallet.c)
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

Do not disable SELinux or install a generated policy exception to make a test
pass. The optional sandbox test can encounter a D-Bus domain transition
denial under no-new-privileges or a nosuid mount. This is separate from the
normal module path, which never invokes dbus-run-session. Preserve the audit
event and report the exact package versions and test name.

Report security problems privately to the project maintainer. Never include
passwords, wallet files, environment dumps or raw session logs in public reports.
