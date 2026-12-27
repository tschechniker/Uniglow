#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Downloads git-cliff for the CI (x86_64) and checks it against a fixed hash.
#
# Usage: scripts/install_git_cliff.sh <directory>

set -eu

version=2.14.2
sha256=24f397c733add5390fdceee3a2088588ab0d5f944ce00d34cb7029b888cf2db4

[ $# -eq 1 ] || { echo 'usage: install_git_cliff.sh <directory>' >&2; exit 2; }

archive=$(mktemp)
trap 'rm -f "$archive"' EXIT
curl --fail --silent --show-error --location --retry 3 --output "$archive" \
  "https://github.com/orhun/git-cliff/releases/download/v$version/git-cliff-$version-x86_64-unknown-linux-gnu.tar.gz"
printf '%s  %s\n' "$sha256" "$archive" | sha256sum --check --quiet
mkdir -p "$1"
tar -xzf "$archive" -C "$1" --strip-components=1 "git-cliff-$version/git-cliff"
