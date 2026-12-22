#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
case "${1:-}" in
    --help|-h) echo 'Usage: kesame-uninstall [--dry-run]'; exit 0 ;;
    --dry-run|'') ;;
    *) echo 'Usage: kesame-uninstall [--dry-run]' >&2; exit 2 ;;
esac
(( $# <= 1 )) || exit 2
# shellcheck source=/dev/null
source /etc/os-release
case "$ID" in
    fedora) remove=(dnf remove --no-autoremove kesame) ;;
    debian|ubuntu) remove=(apt-get remove kesame) ;;
    arch) remove=(pacman -R kesame) ;;
    *) echo "Unsupported distribution $ID." >&2; exit 1 ;;
esac
if [[ ${1:-} == --dry-run ]]; then
    echo "Disable Kesame and run sudo ${remove[*]}"
    exit 0
fi
if [[ ! -x /usr/bin/kesame ]]; then
    echo "No Kesame command found. No changes made."
    exit 0
fi
# Do not leave a dangling rule if a package manager does not honor pre-remove failures.
sudo /usr/bin/kesame disable
sudo "${remove[@]}"
