#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Also distributed as the release bootstrap. Download and build without root.
set -euo pipefail
main() (
    base=https://github.com/Skyost/Kesame/releases/latest/download
    mode=--upgrade
    force=0
    case "${1:-}" in
        --install) mode= ;;
        --force) force=1 ;;
        --dry-run) echo "Fetch $base/kesame.tar.gz, check SHA-256, build and update without changing activation."; exit 0 ;;
        --help|-h) echo 'Usage: kesame-update [--dry-run | --force | --install]'; exit 0 ;;
        '') ;;
        *) exit 2 ;;
    esac
    (( $# <= 1 && EUID != 0 )) || { echo 'Run as your desktop user.' >&2; exit 1; }
    if [[ $mode == --upgrade && ! -x /usr/bin/kesame ]]; then
        echo 'Kesame is not installed.' >&2
        exit 1
    fi
    # Use a private, executable directory. Some distributions mount /tmp noexec.
    cache=${XDG_CACHE_HOME:-"$HOME/.cache"}
    mkdir -p -- "$cache"
    dir=$(mktemp -d "$cache/kesame.XXXXXXXX")
    trap 'rm -r -- "$dir"' EXIT
    cd "$dir"
    fetch=(curl --proto '=https' --proto-redir '=https' --fail --silent --show-error --location --retry 2)
    digest=$("${fetch[@]}" "$base/kesame.tar.gz.sha256")
    [[ $digest =~ ^[0-9a-f]{64}$ ]] || { echo 'Invalid release checksum.' >&2; exit 1; }
    "${fetch[@]}" "$base/kesame.tar.gz" -o kesame.tar.gz
    printf '%s  kesame.tar.gz\n' "$digest" | sha256sum --check --strict -
    tar -xzf kesame.tar.gz --no-same-owner --no-same-permissions
    if [[ $mode == --upgrade && -f /usr/share/kesame/version ]]; then
        installed=$(< /usr/share/kesame/version)
        incoming=$(< kesame/VERSION)
        [[ $incoming =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || exit 1
        # Rebuild the same version against the current system, but never downgrade.
        if (( force )) && [[ $incoming == "$installed" ]]; then
            echo "Rebuilding Kesame $installed."
        elif [[ $(printf '%s\n' "$installed" "$incoming" | sort -V | tail -1) == "$installed" ]]; then
            echo "Kesame $installed is already up to date."
            exit 0
        fi
    fi
    # Keep package manager prompts attached to the terminal when invoked via a pipe.
    if [[ -p /dev/stdin ]]; then
        bash kesame/scripts/install.sh ${mode:+"$mode"} </dev/tty
    else
        bash kesame/scripts/install.sh ${mode:+"$mode"}
    fi
)
main "$@"
