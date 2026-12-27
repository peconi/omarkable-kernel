#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# build.sh: omarkable's kernel for the reMarkable Paper Pro (ferrari), built from reMarkable's
# published source (source/pin.env), on a Linux host (x86_64 or arm64) with an aarch64 cross
# compiler. Nothing here touches a tablet.
#
#   ./build.sh [all]          fetch, kernel, fit, stock-modules, package
#   ./build.sh fetch          download and verify the source tarball (fetch.sh)
#   ./build.sh initramfs      the initramfs built into omarkable's kernel: initramfs/omk-cryptinit.c
#                             as a static /init and its gen_init_cpio list (the kernel step runs it)
#   ./build.sh kernel         omarkable's kernel: Image, modules, the base/gpu/vpu-probe DTBs
#   ./build.sh fit            the three fitImages from the kernel step
#   ./build.sh stock-modules  extra drivers for the STOCK kernel (skipped without STOCK_CRCS)
#   ./build.sh package        artifacts, SHA256SUMS and build-info.txt into $OUT
#
# Environment:
#   W              work dir: source, build trees, staging (default ~/omarkable-build/kernel-work)
#   OUT            artifacts (default ~/omarkable-build/kernel-out)
#   JOBS           make -j (default: every CPU when the 1-minute load is under 2 and no
#                  gradle/java/kotlin process runs, else 4: the build host is shared)
#   NICE           nice level for make (default 19)
#   CROSS_COMPILE  default aarch64-linux-gnu-
#   STOCK_CRCS     the stock kernel's export CRCs, "0xCRC name" per line (tools/stock-abi.sh)
#   STOCK_MODULES  optional copy of the tablet's /lib/modules/<stock release> (tools/stock-abi.sh)
#
# Host packages (Ubuntu 24.04): gcc-aarch64-linux-gnu libc6-dev-arm64-cross make bc bison flex
# libssl-dev libelf-dev kmod u-boot-tools device-tree-compiler python3 zstd curl.
#
# Reproducible: SOURCE_DATE_EPOCH (from source/pin.env) fixes every timestamp, the build user,
# host and version number are fixed, modules are not signed (no random key), tarballs are
# written with sorted names, fixed owners and mtimes, gzip -n. Same host toolchain, same bytes.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=source/pin.env
. "$here/source/pin.env"
W=${W:-$HOME/omarkable-build/kernel-work}
OUT=${OUT:-$HOME/omarkable-build/kernel-out}
NICE=${NICE:-19}
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$OMK_SOURCE_DATE_EPOCH}
export KBUILD_BUILD_TIMESTAMP
KBUILD_BUILD_TIMESTAMP=$(date -u -d "@$SOURCE_DATE_EPOCH" '+%a %b %e %H:%M:%S UTC %Y')
export KBUILD_BUILD_USER=omarkable KBUILD_BUILD_HOST=omarkable-kernel KBUILD_BUILD_VERSION=1
export LC_ALL=C TZ=UTC
umask 022

SRC=$W/src
B_OMK=$W/build-omarkable
B_STOCK=$W/build-stock
OMK_RELEASE=6.12.49$OMK_LOCALVERSION
VARIANTS="gpu vpu-probe"

log() { printf '[%s] build: %s\n' "$(date -u +%H:%M:%S)" "$*"; }
die() { printf 'build: ERROR: %s\n' "$*" >&2; exit 1; }

if [ -z "${JOBS:-}" ]; then
  load=$(cut -d' ' -f1 /proc/loadavg)
  if awk -v l="$load" 'BEGIN { exit !(l < 2) }' && ! pgrep -f 'gradle|kotlin|java' >/dev/null; then
    JOBS=$(nproc)
  else
    JOBS=4
  fi
fi

# make with the fixed environment; LOCALVERSION= keeps setlocalversion from adding a "+" when
# the work dir happens to sit inside a git checkout.
kmake() { nice -n "$NICE" make -C "$SRC" LOCALVERSION= "$@"; }

sha256() { sha256sum "$1" | cut -d' ' -f1; }

# Every "CONFIG_X=v" and "# CONFIG_X is not set" line of FRAGMENT must hold in CONFIG.
check_fragment() {
  local config=$1 fragment=$2 bad=0 line sym
  while IFS= read -r line; do
    case $line in
      CONFIG_*=*)
        grep -qxF -- "$line" "$config" || { echo "  wanted $line, got: $(grep -E "^(# )?${line%%=*}[= ]" "$config" || echo 'absent')"; bad=1; } ;;
      "# CONFIG_"*" is not set")
        sym=${line#\# }; sym=${sym%% *}
        if grep -qE "^$sym=" "$config"; then echo "  wanted $line, got: $(grep -E "^$sym=" "$config")"; bad=1; fi ;;
    esac
  done < "$fragment"
  return $bad
}

step_fetch() {
  TARBALL=$(W=$W "$here/fetch.sh" | tail -1)
  [ -f "$TARBALL" ] || die "fetch.sh gave no tarball"
}

# Pristine source plus patches/ and the DTB variant wrappers, re-extracted whenever the tarball,
# a patch or a dts file changes (the build trees are then started over too).
step_source() {
  step_fetch
  local want have p v rev
  want=$( { echo "$RM_TARBALL_SHA256"; for p in "$here"/patches/*.patch "$here"/dts/*.dtsi; do sha256 "$p"; done; } | sha256sum | cut -c1-16)
  have=$(cat "$SRC/.omk-stamp" 2>/dev/null || true)
  [ "$want" = "$have" ] && return 0
  log "unpacking $RM_TARBALL (stamp $want)"
  rm -rf "$SRC.part" "$SRC" "$B_OMK" "$B_STOCK"
  mkdir -p "$SRC.part"
  tar -xzf "$TARBALL" -C "$SRC.part" --strip-components=1
  for p in "$here"/patches/*.patch; do
    log "patch $(basename "$p")"
    patch -d "$SRC.part" -p1 --forward --batch --no-backup-if-mismatch -s -i "$p"
  done
  local dts=$SRC.part/arch/arm64/boot/dts/freescale
  for v in $VARIANTS; do
    cp "$here/dts/omarkable-$v.dtsi" "$dts/"
    for rev in c d e f; do
      printf '// SPDX-License-Identifier: GPL-2.0-only\n// Generated by omarkable-kernel build.sh: reMarkable ferrari rev %s + omarkable-%s.dtsi\n#include "ferrari-rev-%s.dts"\n#include "omarkable-%s.dtsi"\n' \
        "$rev" "$v" "$rev" "$v" > "$dts/ferrari-rev-$rev-omk-$v.dts"
      printf 'dtb-$(CONFIG_ARCH_MXC) += ferrari-rev-%s-omk-%s.dtb\n' "$rev" "$v" >> "$dts/Makefile"
    done
  done
  echo "$want" > "$SRC.part/.omk-stamp"
  mv "$SRC.part" "$SRC"
}

# The initramfs (config/omarkable.config, CONFIG_INITRAMFS_SOURCE): initramfs/omk-cryptinit.c as a
# static, stripped /init plus the list gen_init_cpio reads, both in the build tree, where make runs
# (the list names its file relative to it, so the .config does not depend on the work dir). Files
# are replaced only when their bytes change, so an unchanged initramfs does not relink the kernel.
# Kbuild gives every cpio member the KBUILD_BUILD_TIMESTAMP mtime (gen_init_cpio -t), so the
# archive is reproducible too.
INITRAMFS_CFLAGS="-static -Os -Wall -Wextra -Werror -fno-ident"
step_initramfs() {
  local d=$B_OMK/omk-initramfs t f
  mkdir -p "$d"
  t=$(mktemp -d "$d/.new.XXXXXX")
  # shellcheck disable=SC2086  # the flags are words on purpose
  "${CROSS_COMPILE}gcc" $INITRAMFS_CFLAGS -ffile-prefix-map="$here/initramfs"=. \
    -o "$t/omk-cryptinit" "$here/initramfs/omk-cryptinit.c" || die "omk-cryptinit did not build"
  "${CROSS_COMPILE}strip" --strip-all "$t/omk-cryptinit"
  # The release build only: the host test variant (OMK_TEST) loads user keys from a file-named
  # command line and exits instead of rebooting; none of that may reach a tablet.
  if grep -aqF -e ':user:' -e 'omk-test-cmdline' "$t/omk-cryptinit"; then die "omk-cryptinit carries the OMK_TEST variant"; fi
  for f in /proc/cmdline trusted /dev/mmcblk; do
    grep -aqF -- "$f" "$t/omk-cryptinit" || die "omk-cryptinit lacks '$f' (not the release build?)"
  done
  cat > "$t/initramfs.list" <<'EOF'
# omarkable's initramfs (initramfs/omk-cryptinit.c): one static program, no vendor files.
# usr/gen_init_cpio format; the file path is relative to the kernel build tree.
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/kmsg 0644 0 0 c 1 11
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /newroot 0755 0 0
dir /bootarea 0755 0 0
file /init omk-initramfs/omk-cryptinit 0755 0 0
EOF
  for f in omk-cryptinit initramfs.list; do
    cmp -s "$t/$f" "$d/$f" || mv -f "$t/$f" "$d/$f"
  done
  rm -rf "$t"
  log "initramfs: /init = omk-cryptinit, $(stat -c %s "$d/omk-cryptinit") bytes, sha256 $(sha256 "$d/omk-cryptinit" | cut -c1-16)"
}

configure() { # BUILD_DIR LOCALVERSION FRAGMENT...
  local o=$1 lv=$2 f
  shift 2
  mkdir -p "$o"
  kmake O="$o" -s ferrari_defconfig
  "$SRC/scripts/config" --file "$o/.config" --set-str LOCALVERSION "$lv" --disable LOCALVERSION_AUTO
  for f in "$@"; do
    (cd "$o" && "$SRC/scripts/kconfig/merge_config.sh" -m -O "$o" "$o/.config" "$f" > "$o/merge.log" 2>&1) \
      || { cat "$o/merge.log"; die "merge_config failed for $f"; }
  done
  kmake O="$o" -s olddefconfig
  for f in "$@"; do
    check_fragment "$o/.config" "$f" || die "$(basename "$f") did not land as written (above)"
  done
  grep -qxF "CONFIG_LOCALVERSION=\"$lv\"" "$o/.config" || die "CONFIG_LOCALVERSION is not \"$lv\""
  # kernelrelease reads include/config/auto.conf, which olddefconfig does not rewrite.
  kmake O="$o" -s syncconfig
}

step_kernel() {
  step_source
  step_initramfs
  log "omarkable kernel: configure ($OMK_RELEASE, jobs $JOBS, nice $NICE)"
  configure "$B_OMK" "$OMK_LOCALVERSION" "$here/config/omarkable.config"
  local rel
  rel=$(kmake O="$B_OMK" -s kernelrelease)
  [ "$rel" = "$OMK_RELEASE" ] || die "kernel release is '$rel', want '$OMK_RELEASE'"
  local dtbs=() rev v
  for rev in c d e f; do
    dtbs+=("freescale/ferrari-rev-$rev.dtb")
    for v in $VARIANTS; do dtbs+=("freescale/ferrari-rev-$rev-omk-$v.dtb"); done
  done
  log "omarkable kernel: make Image modules and ${#dtbs[@]} DTBs"
  kmake O="$B_OMK" -j"$JOBS" Image modules "${dtbs[@]}" > "$W/build-omarkable.log" 2>&1 \
    || { tail -40 "$W/build-omarkable.log"; die "kernel build failed (full log: $W/build-omarkable.log)"; }
  log "omarkable kernel: built ($(grep -c . "$B_OMK/modules.order") modules)"
  # The probe's whole argument rests on these node paths (dts/omarkable-vpu-probe.dtsi).
  local d=$B_OMK/arch/arm64/boot/dts/freescale p
  for p in /vpu_g1@38300000 /vpu_g2@38310000 /vpu_h1@38320000 /soc@0/blk-ctrl@38330000; do
    [ "$(fdtget -t s "$d/ferrari-rev-f-omk-vpu-probe.dtb" "$p" status)" = okay ] || die "vpu-probe DTB: $p is not okay"
    [ "$(fdtget -t s "$d/ferrari-rev-f.dtb" "$p" status)" = disabled ] || die "base DTB: $p is not disabled"
  done
  [ "$(fdtget -t s "$d/ferrari-rev-f-omk-gpu.dtb" /gpu@38000000 compatible)" = vivante,gc ] || die "gpu DTB: /gpu@38000000 is not vivante,gc"
  [ "$(fdtget -t s "$d/ferrari-rev-f-omk-gpu.dtb" /gpu@38000000 status)" = okay ] || die "gpu DTB: /gpu@38000000 is not okay"
  # The Image itself must carry this build's initramfs: the archive between __irf_start and
  # __irf_end, its /init byte-identical to omk-cryptinit, its members exactly the list's.
  python3 "$here/tools/initramfs-check.py" "$B_OMK/arch/arm64/boot/Image" "$B_OMK/System.map" \
    "$B_OMK/omk-initramfs/omk-cryptinit" "$B_OMK/omk-initramfs/initramfs.list" \
    || die "the Image does not carry this build's initramfs"
}

step_fit() {
  [ -f "$B_OMK/arch/arm64/boot/Image" ] || die "no kernel yet: ./build.sh kernel"
  local d=$B_OMK/arch/arm64/boot/dts/freescale v name suffix its
  mkdir -p "$W/fit"
  for v in base $VARIANTS; do
    if [ "$v" = base ]; then name=fitImage suffix=; else name=fitImage-$v suffix=-omk-$v; fi
    its=$W/fit/$name.its
    "$here/tools/make-its.sh" "omarkable kernel $OMK_RELEASE ($v)" "$B_OMK/arch/arm64/boot/Image" \
      "$d/ferrari-rev-c$suffix.dtb" "$d/ferrari-rev-d$suffix.dtb" "$d/ferrari-rev-e$suffix.dtb" "$d/ferrari-rev-f$suffix.dtb" > "$its"
    mkimage -f "$its" "$W/fit/$name" > "$W/fit/$name.mkimage.log"
    # The configuration names are the contract with reMarkable's U-Boot.
    local c
    for c in c d e f; do
      grep -q "Configuration .*(conf-freescale_ferrari-rev-$c.dtb)" <(dumpimage -l "$W/fit/$name") \
        || die "$name lacks conf-freescale_ferrari-rev-$c.dtb"
    done
    log "fit: $name $(stat -c %s "$W/fit/$name") bytes"
  done
  # Optional: the base DTBs against the ones in a stock fitImage the user copied from their own
  # tablet (STOCK_FIT=/path/to/fitImage). They should be byte-identical: same source, same dtc.
  if [ -n "${STOCK_FIT:-}" ]; then
    local i=1 rev same=0
    for rev in c d e f; do
      # reMarkable's own build names the images fdt-ferrari-rev-<rev>.dtb (ferrari.its says
      # fdt-freescale_...); only the configuration names matter to U-Boot, and those agree.
      grep -qE "Image $i \(fdt-(freescale_)?ferrari-rev-$rev\.dtb\)" <(dumpimage -l "$STOCK_FIT") || die "STOCK_FIT: image $i is not rev $rev"
      dumpimage -T flat_dt -p "$i" -o "$W/fit/stock-rev-$rev.dtb" "$STOCK_FIT" > /dev/null
      if cmp -s "$W/fit/stock-rev-$rev.dtb" "$d/ferrari-rev-$rev.dtb"; then same=$((same + 1)); else log "fit: rev $rev DTB differs from the stock one"; fi
      rm -f "$W/fit/stock-rev-$rev.dtb"
      i=$((i + 1))
    done
    log "fit: $same of 4 base DTBs byte-identical to the stock fitImage's"
  fi
}

step_stock_modules() {
  if [ -z "${STOCK_CRCS:-}" ]; then
    log "stock-modules: skipped (set STOCK_CRCS, see tools/stock-abi.sh)"
    return 0
  fi
  [ -f "$STOCK_CRCS" ] || die "STOCK_CRCS=$STOCK_CRCS does not exist"
  step_source
  local o=$B_STOCK rel
  log "stock modules: stage 1, the stock config alone ($RM_STOCK_RELEASE)"
  configure "$o" "${RM_STOCK_RELEASE#6.12.49}"
  rel=$(kmake O="$o" -s kernelrelease)
  [ "$rel" = "$RM_STOCK_RELEASE" ] || die "stock kernel release is '$rel', want '$RM_STOCK_RELEASE'"
  kmake O="$o" -j"$JOBS" Image modules > "$W/build-stock-1.log" 2>&1 \
    || { tail -40 "$W/build-stock-1.log"; die "stock build failed ($W/build-stock-1.log)"; }
  mkdir -p "$W/stock-ref"
  cp "$o/modules.order" "$W/stock-ref/modules.order"
  cp "$o/Module.symvers" "$W/stock-ref/Module.symvers"
  cp "$o/.config" "$W/stock-ref/config"
  sha256 "$o/vmlinux" > "$W/stock-ref/vmlinux.sha256"
  cp "$o/System.map" "$W/stock-ref/System.map"

  log "stock modules: stage 2, + config/stock-modules.config"
  cp "$W/stock-ref/config" "$o/.config"
  (cd "$o" && "$SRC/scripts/kconfig/merge_config.sh" -m -O "$o" "$o/.config" "$here/config/stock-modules.config" > "$o/merge.log" 2>&1) \
    || { cat "$o/merge.log"; die "merge_config failed"; }
  kmake O="$o" -s olddefconfig
  kmake O="$o" -s syncconfig
  check_fragment "$o/.config" "$here/config/stock-modules.config" || die "stock-modules.config did not land as written"
  diff <(grep '^CONFIG_' "$W/stock-ref/config") <(grep '^CONFIG_' "$o/.config") > "$W/stock-ref/config.diff" || true
  kmake O="$o" -j"$JOBS" Image modules > "$W/build-stock-2.log" 2>&1 \
    || { tail -40 "$W/build-stock-2.log"; die "stock build with the extra drivers failed ($W/build-stock-2.log)"; }
  # The gate: the extra drivers must not have changed one byte of the kernel image.
  if [ "$(sha256 "$o/vmlinux")" != "$(cat "$W/stock-ref/vmlinux.sha256")" ]; then
    echo "symbols added (+) or removed (-) in vmlinux:"
    diff <(awk '{ print $3 }' "$W/stock-ref/System.map" | sort -u) <(awk '{ print $3 }' "$o/System.map" | sort -u) | grep '^[<>]' | sed 's/^</-/; s/^>/+/' | head -40 || true
    die "vmlinux changed when the extra drivers were added; a line of stock-modules.config reaches built-in code (config diff: $W/stock-ref/config.diff)"
  fi
  log "stock modules: vmlinux unchanged ($(cut -c1-16 "$W/stock-ref/vmlinux.sha256"))"

  local new=$W/stock-staging
  rm -rf "$new" "$W/stock-out"
  mkdir -p "$new"
  comm -13 <(sort "$W/stock-ref/modules.order") <(sort "$o/modules.order") > "$W/stock-ref/new.order"
  [ -s "$W/stock-ref/new.order" ] || die "no new modules"
  local m
  while IFS= read -r m; do
    m=${m%.ko}; m=${m%.o}.ko
    "${CROSS_COMPILE}strip" --strip-debug -o "$new/$(basename "$m")" "$o/$m"
  done < "$W/stock-ref/new.order"
  python3 "$here/tools/modcrc.py" --kernel-crcs "$STOCK_CRCS" ${STOCK_MODULES:+--stock-modules "$STOCK_MODULES"} \
    --symvers "$o/Module.symvers" --stock-symvers "$W/stock-ref/Module.symvers" --stock-order "$W/stock-ref/modules.order" \
    --vermagic "$RM_STOCK_RELEASE SMP preempt mod_unload modversions aarch64" --out "$W/stock-out" "$new"/*.ko \
    | tee "$W/stock-out.log"
}

reprotar() { # OUT.tar.gz DIR (contents of DIR)
  tar -C "$2" --sort=name --mtime="@$SOURCE_DATE_EPOCH" --owner=0 --group=0 --numeric-owner \
    --pax-option=exthdr.name=%d/PaxHeaders/%f,delete=atime,delete=ctime -cf - . | gzip -n -9 > "$1"
}

step_package() {
  [ -f "$W/fit/fitImage" ] || die "no fitImage yet: ./build.sh kernel fit"
  log "package: modules_install"
  rm -rf "$W/staging"
  kmake O="$B_OMK" INSTALL_MOD_PATH="$W/staging" INSTALL_MOD_STRIP=1 DEPMOD="$(command -v depmod || echo /usr/sbin/depmod)" -s modules_install
  [ -s "$W/staging/lib/modules/$OMK_RELEASE/modules.dep" ] || die "modules_install left no modules.dep (depmod missing?)"
  rm -f "$W/staging/lib/modules/$OMK_RELEASE/build" "$W/staging/lib/modules/$OMK_RELEASE/source"
  rm -rf "$OUT.part"
  mkdir -p "$OUT.part/dtbs"
  local v d=$B_OMK/arch/arm64/boot/dts/freescale
  cp "$W/fit/fitImage" "$OUT.part/"
  # the same static program as the image's /init, for the installer's tool mode (new-key, open)
  cp "$B_OMK/omk-initramfs/omk-cryptinit" "$OUT.part/"
  for v in $VARIANTS; do cp "$W/fit/fitImage-$v" "$OUT.part/"; done
  for v in "" $(for x in $VARIANTS; do echo "-omk-$x"; done); do
    cp "$d"/ferrari-rev-[cdef]"$v".dtb "$OUT.part/dtbs/"
  done
  reprotar "$OUT.part/modules-$OMK_RELEASE.tar.gz" "$W/staging"
  cp "$B_OMK/.config" "$OUT.part/config-$OMK_RELEASE"
  if [ -d "$W/stock-out/ready" ]; then
    rm -rf "$W/stock-pkg"
    mkdir -p "$W/stock-pkg"
    cp -R "$W/stock-out"/. "$W/stock-pkg/"
    reprotar "$OUT.part/stock-modules-$RM_STOCK_RELEASE.tar.gz" "$W/stock-pkg"
    cp "$W/stock-out/manifest.tsv" "$OUT.part/stock-modules-manifest.tsv"
  fi
  {
    echo "omarkable-kernel $(git -C "$here" describe --always --dirty 2>/dev/null || echo unknown)"
    echo "source        $RM_REPO@$RM_COMMIT ($RM_BRANCH) $RM_TARBALL sha256 $RM_TARBALL_SHA256"
    echo "patches       $(cd "$here/patches" && ls *.patch | tr '\n' ' ')"
    echo "release       $OMK_RELEASE (stock: $RM_STOCK_RELEASE)"
    echo "compiler      $("${CROSS_COMPILE}gcc" --version | head -1)"
    echo "binutils      $("${CROSS_COMPILE}ld" --version | head -1)"
    echo "mkimage       $(mkimage -V | head -1)"
    echo "epoch         $SOURCE_DATE_EPOCH ($KBUILD_BUILD_TIMESTAMP)"
    echo "modules       $(grep -c . "$B_OMK/modules.order") in modules-$OMK_RELEASE.tar.gz"
    echo "initramfs     /init = omk-cryptinit sha256 $(sha256 "$B_OMK/omk-initramfs/omk-cryptinit") ($INITRAMFS_CFLAGS)"
    echo "libc          static glibc $("${CROSS_COMPILE}gcc" -dM -E -include features.h -x c /dev/null | awk '$2 == "__GLIBC__" { M = $3 } $2 == "__GLIBC_MINOR__" { m = $3 } END { print M "." m }')$(v=$(dpkg-query -W -f='${Version}' libc6-dev-arm64-cross 2>/dev/null) && echo " (Ubuntu libc6-dev-arm64-cross $v)")"
    if [ -f "$W/stock-out/manifest.tsv" ]; then
      echo "stock set     $(awk -F'\t' 'NR>1 { n[$2]++ } END { printf "%d ready, %d pending, %d unresolved", n["ready"], n["pending"], n["unresolved"] }' "$W/stock-out/manifest.tsv")"
    fi
  } > "$OUT.part/build-info.txt"
  (cd "$OUT.part" && find . -type f ! -name SHA256SUMS -printf '%P\n' | sort | xargs sha256sum > SHA256SUMS)
  rm -rf "$OUT"
  mv "$OUT.part" "$OUT"
  log "package: $OUT"
  cat "$OUT/build-info.txt"
}

step=${1:-all}
case $step in
  all) step_kernel; step_fit; step_stock_modules; step_package ;;
  fetch) step_fetch; echo "$TARBALL" ;;
  source) step_source ;;
  initramfs) step_source; step_initramfs ;;
  kernel) step_kernel ;;
  fit) step_fit ;;
  stock-modules) step_stock_modules ;;
  package) step_package ;;
  *) sed -n '2,27p' "$0"; exit 2 ;;
esac
