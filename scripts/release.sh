#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Produce locally reviewable assets. No upload or git operations.
set -euo pipefail
cd "$(dirname -- "${BASH_SOURCE[0]}")/.."
version=$(sed -nE 's/^project\(Kesame VERSION ([0-9]+\.[0-9]+\.[0-9]+) .*/\1/p' CMakeLists.txt)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || exit 1
mkdir -p out
dir=$(mktemp -d "$PWD/out/release.XXXXXXXX")
trap 'rm -r -- "$dir"' EXIT
mkdir "$dir/kesame"
printf '%s\n' "$version" > "$dir/kesame/VERSION"
# Use an allowlist to keep build caches, editor swap files and local state out.
tar -cf - CMakeLists.txt cmake/PrivateKWallet.cmake cmake/affected-kwallet.sha256 LICENSE README.md SECURITY.md INSTALL.md \
    src/*.{cpp,hpp,py,conf,in,path} tests/*.{cpp,py,sh} scripts/*.sh \
    packaging/preun.sh packaging/prerm packaging/arch/{PKGBUILD,kesame.install} \
    | tar -xf - -C "$dir/kesame"
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 -C "$dir" -czf out/kesame.tar.gz kesame
sha256sum out/kesame.tar.gz | cut -d' ' -f1 > out/kesame.tar.gz.sha256
sed 's/^main "\$@"$/main --install "$@"/' scripts/update.sh > out/install.sh
chmod +x out/install.sh
printf 'Assets for v%s are ready in out/. No files were uploaded.\n' "$version"
