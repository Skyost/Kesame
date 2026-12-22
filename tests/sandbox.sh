#!/usr/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# The host home, runtime directory, PAM configuration and buses are never mounted.
set -euo pipefail
if [[ ${1:-} != inside && ${1:-} != session ]]; then
    (( UID != 0 )) || exit 2
    if [[ -e /sys/fs/selinux/enforce ]] || { command -v selinuxenabled >/dev/null && selinuxenabled; }; then
        echo "Skipping the private D-Bus test on SELinux hosts. Keep the system policy intact."
        exit 77
    fi
    exec bwrap --die-with-parent --unshare-all --new-session --clearenv \
      --ro-bind /usr /usr --symlink usr/bin /bin --symlink usr/lib64 /lib64 --symlink usr/lib /lib \
      --dev /dev --proc /proc --tmpfs /tmp --tmpfs /run --tmpfs /home --tmpfs /etc \
      --ro-bind "$1" /driver --ro-bind "$2" /test.so --ro-bind "$0" /kesame-fixture \
      --setenv PATH /usr/bin:/bin --setenv HOME /home/fixture --setenv USER fixture \
      --setenv XDG_RUNTIME_DIR /run/fake --setenv XDG_SESSION_TYPE wayland \
      --setenv LANG C.UTF-8 --setenv QT_QPA_PLATFORM offscreen --chdir /tmp \
      /bin/bash /kesame-fixture inside
fi
[[ "$0" = /kesame-fixture && -e /test.so && "$HOME" = /home/fixture && "$XDG_RUNTIME_DIR" = /run/fake ]]
if [[ $1 = inside ]]; then
    umask 077
    mkdir -p "$HOME/.local/share/kwalletd" "$HOME/.config" /run/fake /etc/pam.d
    password_field=$(printf '%s\n' kesame-disposable-test-only | openssl passwd -6 -stdin)
    printf 'fixture:%s:%s:%s:Fixture:/home/fixture:/bin/bash\n' "$password_field" "$UID"  "$(id -g)" > /etc/passwd
    printf 'fixture:x:%s:\n' "$(id -g)" > /etc/group
    printf 'passwd: files\ngroup: files\n' > /etc/nsswitch.conf
    printf '[Wallet]\nEnabled=true\nFirst Use=false\nLaunch Manager=false\n' > "$HOME/.config/kwalletrc"
    dbus-uuidgen > /etc/machine-id
    exec dbus-run-session -- /bin/bash /kesame-fixture session
fi
[[ $(id -un) = fixture && -n "$DBUS_SESSION_BUS_ADDRESS" ]]
marker=/run/fake/kesame-test.once
for check in other fail cancel login; do
    /driver "$check" /test.so
    [[ ! -e $marker && ! -S /run/fake/kwallet5.socket ]]
done
/driver open /test.so
[[ -f $marker ]]
locked() {
    busctl --user --auto-start=no --timeout=1s get-property org.freedesktop.secrets \
        /org/freedesktop/secrets/aliases/default org.freedesktop.Secret.Collection Locked 2>/dev/null
}
wait_for() {
    for ((i=0; i<80; ++i)); do
        if [[ $(locked || :) = "b $1" ]]; then return 0; fi
        sleep 0.05
    done
    busctl --user list --no-pager
    busctl --user tree org.freedesktop.secrets --no-pager
    echo "Expected Locked=$1" >&2
    exit 1
}
wait_for false
/driver repeat /test.so
[[ $(locked) = 'b false' ]]
echo "Private wallet created and opened. Testing a new login with an existing wallet."
[[ -s $HOME/.local/share/kwalletd/kdewallet.kwl && -s $HOME/.local/share/kwalletd/kdewallet.salt ]]
# Lock only this throwaway collection on the private bus.
busctl --user call org.freedesktop.secrets /org/freedesktop/secrets org.freedesktop.Secret.Service Lock ao 1 \
    /org/freedesktop/secrets/aliases/default
wait_for true
/driver repeat /test.so
[[ $(locked) = 'b true' ]]
unlink "$marker"
/driver fail /test.so
[[ $(locked) = 'b true' ]]
/driver open /test.so
wait_for false
echo "Private wallet reopened by KDE after successful refresh only."
