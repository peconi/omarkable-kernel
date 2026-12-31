#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the charge behaviour of drivers/power/supply/max77963-charger.c
# (see harness.c).
#
#   tests/max77963-behaviour/run.sh MAX77963_CHARGER_C [-v]
#
# MAX77963_CHARGER_C: the driver source to test, e.g. reMarkable's file from
# the pinned tarball (red: no buck-only mode) or the same file with
# patches/0011 applied (green). Needs a C compiler (cc); runs on Linux and
# macOS. Prints one FAIL line per failed check and "RESULT checks=N
# failures=M"; exits 0 only when every check passes.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=${1:?usage: run.sh MAX77963_CHARGER_C [-v]}
shift
src=$(cd "$(dirname "$src")" && pwd)/$(basename "$src")
[ -f "$src" ] || { echo "run.sh: no such file: $src" >&2; exit 2; }
t=$(mktemp -d "${TMPDIR:-/tmp}/max77963-behaviour.XXXXXX")
trap 'rm -rf "$t"' EXIT
for h in i2c device module pm reboot regmap pm_wakeirq power_supply gpio/consumer \
	 minmax thermal; do
	mkdir -p "$t/inc/linux/$(dirname "$h")"
	echo '#include "kshim.h"' > "$t/inc/linux/$h.h"
done
${CC:-cc} -std=gnu11 -Wall -Wno-unused-function -Wno-unused-variable -Wno-pointer-sign -Werror -O1 -g \
	-I"$here" -I"$t/inc" -DMAX_SRC="\"$src\"" \
	-o "$t/harness" "$here/harness.c"
"$t/harness" "$@"
