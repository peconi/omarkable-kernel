#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# fetch.sh [DIR]: get reMarkable's published kernel source tarball for the pinned release
# (source/pin.env) into DIR (default $W/dl, W defaulting to ~/omarkable-build/kernel-work) and
# verify it. Prints the tarball's path as its last line.
#
# Where the bytes come from, first match wins:
#   1. DIR already holds the tarball with the pinned sha256 (cache).
#   2. The submodule source/linux-imx-rm holds the real tarball (a clone with git-lfs installed).
#   3. A download from GitHub's LFS media endpoint for the pinned commit of reMarkable's repository.
# Whatever the source, the file must match the size and sha256 in source/pin.env, and the Git LFS
# pointer of the submodule when the submodule is checked out at the pinned commit.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=source/pin.env
. "$here/source/pin.env"
W=${W:-$HOME/omarkable-build/kernel-work}
dir=${1:-$W/dl}
url="https://media.githubusercontent.com/media/$RM_REPO/$RM_COMMIT/$RM_TARBALL"
sub="$here/source/linux-imx-rm"

log() { printf 'fetch: %s\n' "$*" >&2; }
die() { printf 'fetch: ERROR: %s\n' "$*" >&2; exit 1; }

sha256_of() {
  if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
  else shasum -a 256 "$1" | cut -d' ' -f1; fi
}
size_of() { stat -c %s "$1" 2>/dev/null || stat -f %z "$1"; }

verify() { # FILE -> 0 when size and sha256 match the pin
  [ -f "$1" ] || return 1
  [ "$(size_of "$1")" = "$RM_TARBALL_SIZE" ] || return 1
  [ "$(sha256_of "$1")" = "$RM_TARBALL_SHA256" ]
}

# The submodule, when checked out: it must be ITS OWN top level (an uninitialised submodule is an
# empty folder of this repository, and git -C would then answer for this repository instead).
if [ -e "$sub/.git" ] && [ "$(git -C "$sub" rev-parse --show-toplevel 2>/dev/null)" = "$(cd "$sub" && pwd -P)" ]; then
  head=$(git -C "$sub" rev-parse HEAD)
  [ "$head" = "$RM_COMMIT" ] || die "submodule source/linux-imx-rm is at $head, the pin says $RM_COMMIT (git submodule update --init)"
  f="$sub/$RM_TARBALL"
  [ -f "$f" ] || die "submodule has no $RM_TARBALL"
  first=$(head -c 40 "$f" | tr -d '\0')
  if [ "${first#version https://git-lfs}" != "$first" ]; then
    oid=$(sed -n 's/^oid sha256://p' "$f")
    psize=$(sed -n 's/^size //p' "$f")
    [ "$oid" = "$RM_TARBALL_SHA256" ] && [ "$psize" = "$RM_TARBALL_SIZE" ] \
      || die "the submodule's LFS pointer ($oid, $psize bytes) differs from source/pin.env"
    log "submodule at $RM_COMMIT, LFS pointer agrees with the pin"
    lfs_file=
  else
    lfs_file=$f
  fi
else
  log "submodule not checked out (git submodule update --init); using the pin alone"
  lfs_file=
fi

mkdir -p "$dir"
out="$dir/$RM_TARBALL"
if verify "$out"; then
  log "cached: $out"
elif [ -n "$lfs_file" ] && verify "$lfs_file"; then
  cp "$lfs_file" "$out.part" && mv "$out.part" "$out"
  log "copied from the submodule (git-lfs)"
else
  log "downloading $url"
  curl -fL --retry 3 -o "$out.part" "$url"
  verify "$out.part" || { rm -f "$out.part"; die "download does not match the pinned size and sha256"; }
  mv "$out.part" "$out"
fi
verify "$out" || die "$out does not match the pin"
log "ok: $RM_TARBALL sha256 $RM_TARBALL_SHA256"
printf '%s\n' "$out"
