#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# stock-abi.sh HOST [DIR]: read, from a reMarkable Paper Pro reachable as ssh HOST (root, stock OS
# in Developer Mode, or omarkable's full mode while it runs the stock kernel: its root carries the
# stock /boot/fitImage and an exact copy of the stock /lib/modules), what build.sh needs to fit
# modules to its STOCK kernel, into DIR (default abi/<stock release>/ in this repository, which
# git ignores):
#
#   kernel.crc   "0xCRC name" for every symbol the stock kernel image exports, read out of the
#                tablet's own /boot/fitImage (tools/kcrc.py) with /proc/kallsyms for the bounds
#   modules/     a copy of /lib/modules/<release> (the stock modules' __versions give the CRCs
#                of symbols that stock modules export)
#
# Read-only on the tablet: it runs cat, uname and tar there, nothing else. The files are derived
# from reMarkable's binaries, so they stay on the machine that runs this and are never committed
# or published; every user reads them from their own tablet. Needs python3 and either dumpimage
# (u-boot-tools) or fdtget (dtc; macOS: brew install dtc) on this machine. The Image is accepted
# only if it carries the running kernel's /proc/version banner (so a /boot/fitImage that is not
# the kernel running now is refused).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=../source/pin.env
. "$here/source/pin.env"
host=${1:?usage: stock-abi.sh HOST [DIR]}
rel=$(ssh "$host" uname -r)
[ "$rel" = "$RM_STOCK_RELEASE" ] || { echo "stock-abi: $host runs $rel, this repository pins $RM_STOCK_RELEASE" >&2; exit 1; }
dir=${2:-$here/abi/$rel}
mkdir -p "$dir"
umask 077
tmp=$(mktemp -d "$dir/.tmp.XXXXXX")
trap 'rm -rf "$tmp" || true' EXIT

ssh "$host" cat /proc/kallsyms > "$tmp/kallsyms"
grep -q ' __start___kcrctab$' "$tmp/kallsyms" || { echo "stock-abi: kallsyms has no addresses (run as root)" >&2; exit 1; }
ssh "$host" cat /boot/fitImage > "$tmp/fitImage"
ssh "$host" cat /proc/version > "$tmp/version"
if command -v dumpimage >/dev/null 2>&1; then
  dumpimage -T flat_dt -p 0 -o "$tmp/Image" "$tmp/fitImage" >/dev/null
else
  # The first image of the FIT, with fdtget: external data (mkimage -E: data-position and
  # data-size, as reMarkable's fitImage has it) or embedded data; checked against its sha256 node.
  fit=$tmp/fitImage
  img=/images/$(fdtget -l "$fit" /images | head -1)
  [ "$(fdtget -t s "$fit" "$img" compression)" = none ] || { echo "stock-abi: $img is compressed" >&2; exit 1; }
  if pos=$(fdtget -t u "$fit" "$img" data-position 2>/dev/null); then
    size=$(fdtget -t u "$fit" "$img" data-size)
    python3 -c 'import sys; f = open(sys.argv[1], "rb"); f.seek(int(sys.argv[2])); open(sys.argv[4], "wb").write(f.read(int(sys.argv[3])))' \
      "$fit" "$pos" "$size" "$tmp/Image"
  else
    fdtget -t r "$fit" "$img" data > "$tmp/Image"
  fi
  if [ "$(fdtget -t s "$fit" "$img/hash-1" algo 2>/dev/null || true)" = sha256 ]; then
    want=$(fdtget -t bx "$fit" "$img/hash-1" value | python3 -c 'import sys; print("".join("%02x" % int(b, 16) for b in sys.stdin.read().split()))')
    have=$(python3 -c 'import hashlib, sys; print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())' "$tmp/Image")
    [ "$want" = "$have" ] || { echo "stock-abi: the kernel image does not match its sha256 in the FIT" >&2; exit 1; }
  fi
fi
python3 -c 'import sys; sys.exit(0 if open(sys.argv[1], "rb").read().strip() in open(sys.argv[2], "rb").read() else 1)' "$tmp/version" "$tmp/Image" \
  || { echo "stock-abi: $host's /boot/fitImage is not the kernel it runs (no '$(cat "$tmp/version")' in it)" >&2; exit 1; }
python3 "$here/tools/kcrc.py" "$tmp/Image" "$tmp/kallsyms" dump > "$tmp/kernel.crc"
mv "$tmp/kernel.crc" "$dir/kernel.crc"

rm -rf "$dir/modules.part"
mkdir -p "$dir/modules.part"
ssh "$host" tar -C "/lib/modules/$rel" -cf - . | tar -C "$dir/modules.part" -xf -
rm -rf "$dir/modules"
mv "$dir/modules.part" "$dir/modules"
echo "stock-abi: $(wc -l < "$dir/kernel.crc") kernel CRCs, $(find "$dir/modules" -name '*.ko*' | wc -l) modules in $dir"
echo "stock-abi: build with STOCK_CRCS=$dir/kernel.crc STOCK_MODULES=$dir/modules ./build.sh stock-modules"
