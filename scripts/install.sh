#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail

usage() {
    cat <<'HELP'
Usage: scripts/install.sh [--build-only | --no-enable | --upgrade] [--dry-run]
Build and test this checkout, then install the native package and enable Kesame
for the current user. Run as the desktop user, without sudo.
  --build-only  Only build and test. Install build dependencies beforehand.
  --no-enable   Install the package without changing the PAM rule.
  --upgrade     Update an installed copy and preserve its activation state.
  --dry-run     Print the plan without installing or building anything.
HELP
}
fail() { printf 'kesame: %s\n' "$*" >&2; exit 1; }
mode=install
dry=0
for arg in "$@"; do
    case "$arg" in
        --help|-h) usage; exit 0 ;;
        --dry-run) dry=1 ;;
        --build-only|--no-enable|--upgrade)
            [[ $mode == install ]] || fail "Select only one mode."
            mode=${arg#--} ;;
        *) usage >&2; exit 2 ;;
    esac
done
(( EUID != 0 )) || fail "Run as your desktop user. The script will call sudo when needed."
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
[[ -f $root/src/kesame.py && -f $root/CMakeLists.txt ]] || fail "Incomplete source checkout."
account=$(id -un)
# shellcheck source=/dev/null
source /etc/os-release
case "$ID" in
    fedora)
        libdir=lib64
        kind=rpm
        deps=(gcc-c++ cmake ninja-build rpm-build pam-devel systemd-devel python3 pkgconf-pkg-config pam-kwallet)
        deps_cmd=(dnf install)
        install_cmd=(dnf install)
        ;;
    debian|ubuntu)
        kind=deb
        deps=(build-essential cmake ninja-build dpkg-dev libpam0g-dev libsystemd-dev pkg-config python3 libpam-kwallet5 kwallet6)
        deps_cmd=(apt-get install)
        # Also replace a local build that has the same version.
        install_cmd=(apt-get install --reinstall)
        ;;
    arch)
        [[ $(uname -m) == x86_64 ]] || fail "Arch packaging targets x86_64."
        libdir=lib
        kind=pkg.tar.zst
        deps=(base-devel cmake ninja pam systemd-libs pkgconf python kwallet-pam kwallet)
        deps_cmd=(pacman -S --needed)
        install_cmd=(pacman -U)
        ;;
    *) fail "Unsupported distribution $ID." ;;
esac
build="$root/build-package"
private_wallet=0
sandbox=OFF
source_dir=
vendor_module=/usr/lib64/security/pam_kwallet5.so
needs_wallet_fix() {
    [[ $ID == fedora && -f $vendor_module ]] || return 1
    local backend
    backend=$(bash "$root/scripts/kwallet.sh" "$vendor_module") || fail "Cannot identify the KDE Wallet package."
    case "$backend" in
        private) return 0 ;;
        native) return 1 ;;
        *) fail "Review compatibility with this Fedora 45 KDE Wallet package." ;;
    esac
}
printf 'Kesame %s on %s for %s (%s)\n' "$mode" "$ID" "$account" "$kind"
if (( dry )); then
    if needs_wallet_fix; then echo "Build a private KDE Wallet module for the affected Fedora package."; fi
    [[ $mode == build-only ]] || printf 'Missing dependencies only: sudo %s %s\n' "${deps_cmd[*]}" "${deps[*]}"
    printf 'Configure, build, run default tests and package under %s\n' "$build"
    [[ $mode == build-only ]] || printf 'sudo %s <package>\n' "${install_cmd[*]}"
    [[ $mode != install ]] || printf 'sudo /usr/bin/kesame enable %s\n' "$account"
    exit 0
fi
if [[ $mode == upgrade ]]; then
    [[ -x /usr/bin/kesame ]] || fail "Kesame is not installed."
fi
install_missing() {
    [[ $mode != build-only ]] || return 0
    local package
    local -a missing=()
    for package in "$@"; do
        case "$ID" in
            fedora) rpm -q --quiet "$package" || missing+=("$package") ;;
            debian|ubuntu)
                [[ $(dpkg-query -W -f='${db:Status-Status}' "$package" 2>/dev/null || :) == installed ]] || missing+=("$package") ;;
            arch) pacman -Qq "$package" >/dev/null 2>&1 || missing+=("$package") ;;
        esac
    done
    if (( ${#missing[@]} )); then sudo "${deps_cmd[@]}" "${missing[@]}"; fi
}
install_missing "${deps[@]}"
if needs_wallet_fix; then
    echo "Detected a supported Fedora KDE Wallet package. Building a private copy for Kesame."
    private_wallet=1
    install_missing libgcrypt-devel elfutils-libelf-devel qt6-qtbase-devel dbus-daemon bubblewrap openssl xz
    # Packaging containers may not support nested user namespaces.
    sandbox=ON
    if [[ $mode == build-only ]]; then sandbox=${KESAME_SANDBOX_TEST:-OFF}; fi
    source_dir=${KESAME_KWALLET_SOURCE_DIR:-}
    if [[ -z $source_dir ]]; then
        mkdir -p "$build"
        work_src=$(mktemp -d "$build/kwallet.XXXXXXXX")
        archive=kwallet-pam-6.8.4.tar.xz
        digest=bcbb0ae9a6c2b28f79d8b33a656d411d042cf8436046bb0e66779f0695ea8210
        (
            cd "$work_src"
            for tree in stable Attic; do
                if curl --proto '=https' --proto-redir '=https' -fsSL --retry 2 --max-time 60 \
                    "https://download.kde.org/$tree/plasma/6.8.4/$archive" -o "$archive"; then break; fi
            done
            printf '%s  %s\n' "$digest" "$archive" | sha256sum --check --strict -
            tar --no-same-owner --no-same-permissions -xJf "$archive"
        )
        source_dir="$work_src/kwallet-pam-6.8.4"
    fi
elif [[ -f /usr/share/kesame/private-backend && $mode != build-only ]]; then
    fail "The vendor KDE Wallet module changed. Review compatibility before replacing the private build."
fi
if [[ $kind == deb ]]; then libdir="lib/$(dpkg-architecture -qDEB_HOST_MULTIARCH)"; fi
if [[ $mode == install ]]; then
    python3 -IB "$root/src/kesame.py" status
fi
cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR="$libdir" \
    -DPAM_DIR="/usr/$libdir/security" -UKESAME_LOCKER \
    -DBUILD_TESTING=ON -DKESAME_SANDBOX_TEST="$sandbox" -DKESAME_KWALLET_SOURCE_DIR="$source_dir"
cmake --build "$build"
ctest --test-dir "$build" --output-on-failure --no-tests=error
# A fresh directory prevents accidentally installing an old or unrelated package.
work=$(mktemp -d "$build/package.XXXXXXXX")
case "$kind" in
    rpm|deb)
        cpack --config "$build/CPackConfig.cmake" -G "${kind^^}" -B "$work"
        ;;
    pkg.tar.zst)
        cp "$root/packaging/arch/PKGBUILD" "$root/packaging/arch/kesame.install" "$build/version" "$work/"
        DESTDIR="$work/stage" cmake --install "$build"
        (cd "$work" && PKGEXT=.pkg.tar.zst makepkg --clean)
        ;;
esac
shopt -s nullglob
packages=()
for candidate in "$work"/kesame[-_]*."$kind"; do
    [[ ${candidate##*/} == kesame-debug-* ]] || packages+=("$candidate")
done
(( ${#packages[@]} == 1 )) || fail "Expected exactly one Kesame package in $work."
package=${packages[0]}
printf 'Package built at %s\n' "$package"
if [[ $mode == build-only ]]; then exit 0; fi
if (( private_wallet )); then
    needs_wallet_fix || fail "KDE Wallet changed during the build."
    rpm -qpl "$package" | grep -Fx /usr/share/kesame/private-backend >/dev/null || fail "Missing private backend."
elif needs_wallet_fix; then
    fail "KDE Wallet changed during the build. Rerun the installer."
fi
# DNF ignores "install" when a build with the same version is already present.
if [[ $kind == rpm ]]; then
    incoming=$(rpm -qp --qf '%{NEVRA}' "$package")
    if installed=$(rpm -q --qf '%{NEVRA}' kesame) && [[ $installed == "$incoming" ]]; then
        install_cmd=(dnf reinstall)
    fi
fi
sudo "${install_cmd[@]}" "$package"
if [[ $mode == install ]]; then
    if ! sudo /usr/bin/kesame enable "$account"; then
        echo 'Package installed but activation failed. Run kesame status or kesame-uninstall.' >&2
        exit 1
    fi
fi
/usr/bin/kesame status
