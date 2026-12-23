#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Select a build before installing its dependencies. The private build also
# checks the actual ELF note with the same expression before installation.
set -euo pipefail
export LC_ALL=C
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
pattern=$(< "$root/src/kwallet.conf")
# shellcheck source=/dev/null
source /etc/os-release
if [[ $ID != fedora || ${VERSION_ID:-} != 45 || $(uname -m) != x86_64 ]]; then
    echo native
    exit 0
fi
package=$(rpm -qf --qf '%{NAME} %{VERSION}-%{RELEASE} %{ARCH}\n' "$1")
if [[ $package =~ $pattern ]]; then
    echo private
else
    echo unsupported
fi
