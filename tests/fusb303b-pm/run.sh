#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of drivers/usb/typec/fusb303b.c across system sleep (see harness.c).
#
#   tests/fusb303b-pm/run.sh FUSB303B_C [-v]
#
# FUSB303B_C: the driver source to test, e.g. reMarkable's file from the
# pinned tarball (red: the charge limit drops in sleep) or the same file with
# patches/0010 applied (green). Needs a C compiler (cc); runs on Linux and macOS.
# Prints one FAIL line per failed check and "RESULT checks=N failures=M";
# exits 0 only when every check passes.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=${1:?usage: run.sh FUSB303B_C [-v]}
shift
src=$(cd "$(dirname "$src")" && pwd)/$(basename "$src")
[ -f "$src" ] || { echo "run.sh: no such file: $src" >&2; exit 2; }
t=$(mktemp -d "${TMPDIR:-/tmp}/fusb303b-pm.XXXXXX")
trap 'rm -rf "$t"' EXIT
for h in bitfield gpio/consumer i2c interrupt kernel module power_supply regmap \
	 spinlock timer workqueue usb/ch9 usb/gadget usb/otg usb/phy usb/role usb/typec; do
	mkdir -p "$t/inc/linux/$(dirname "$h")"
	echo '#include "kshim.h"' > "$t/inc/linux/$h.h"
done
${CC:-cc} -std=gnu11 -Wall -Wno-unused-function -Werror -O1 -g \
	-I"$here" -I"$t/inc" -DFUSB_SRC="\"$src\"" \
	-o "$t/harness" "$here/harness.c"
"$t/harness" "$@"
