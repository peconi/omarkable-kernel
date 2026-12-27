#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# test-init-host.sh: runs omk-cryptinit as PID 1 on a Linux build host, before it ever runs on a tablet
# (docs/testing.md section 8; omarkable docs/encryption-system.md section 9). Needs sudo, gcc with a
# static libc, mkfs.ext4, losetup, dmsetup, unshare, chroot, timeout.
#
# It builds the OMK_TEST variant (command line from a file, root on a loop device, a "user" key in
# place of the CAAM blob, exit 99 instead of a reboot), makes a plain system image and an encrypted
# slot image (boot area + dm-crypt) in a scratch directory, and starts /init in its own PID and mount
# namespace inside a chroot. The system's /sbin/init is a tiny program that prints what it sees.
# Cases: plain slot (argv and environment passed on), encrypted slot, wrong key, invalid crypt.env,
# crypt.env naming another UUID, a plain slot without /sbin/init, a root partition that never
# appears, no root= at all. Every failure must end in exit 99 (a reboot on the tablet).
# Device-mapper names omk-root, omk-boot and omk-t-root are created and removed again.
#   OMK_CRYPTINIT_SRC=FILE   test another copy of the source (initramfs/mutants.sh)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
SRC=${OMK_CRYPTINIT_SRC:-$here/omk-cryptinit.c}
CHROOT=$(PATH=$PATH:/usr/sbin:/sbin command -v chroot) || { echo "no chroot" >&2; exit 3; }
W=$(mktemp -d "${TMPDIR:-/tmp}/omk-cryptinit-test.XXXXXX")
LOOPS=()
pass=0 fail=0
cleanup() {
  set +e
  for n in omk-root omk-boot omk-t-root; do sudo dmsetup remove "$n" 2>/dev/null; sudo rm -f "/dev/$n"; done
  for l in "${LOOPS[@]}"; do sudo losetup -d "$l" 2>/dev/null; done
  sudo rm -rf "$W"
  return 0
}
trap cleanup EXIT INT TERM
ok() { echo "PASS $*"; pass=$((pass + 1)); }
bad() { echo "FAIL $*"; fail=$((fail + 1)); }

for n in omk-root omk-boot omk-t-root; do
  if sudo dmsetup info "$n" >/dev/null 2>&1; then echo "device-mapper name $n is in use on this host; not touching it" >&2; exit 3; fi
done

gcc -static -O2 -Wall -Wextra -Werror -DOMK_TEST -o "$W/init" "$SRC"
cat > "$W/fakeinit.c" <<'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int c, char **v) {
  char id[128] = "?", m[512] = "?", line[512];
  const char *e = getenv("OMK_ENVTEST");
  FILE *f = fopen("/omk-system-id", "r");
  if (f && fgets(id, sizeof id, f)) id[strcspn(id, "\n")] = 0;
  f = fopen("/proc/self/mountinfo", "r");          /* the line for / (proc is not mounted: absent) */
  while (f && fgets(line, sizeof line, f)) if (strstr(line, " / / ")) { line[strcspn(line, "\n")] = 0; snprintf(m, sizeof m, "%s", line); }
  printf("REACHED pid=%d id=%s argv0=%s argv1=%s env=%s\n", getpid(), id, v[0], c > 1 ? v[1] : "-", e ? e : "-");
  return 0;
}
EOF
gcc -static -O2 -o "$W/fakeinit" "$W/fakeinit.c"

mksys() {   # dir id
  mkdir -p "$1/sbin" "$1/dev" "$1/proc" "$1/sys" "$1/run"
  cp "$W/fakeinit" "$1/sbin/init"; echo "$2" > "$1/omk-system-id"
}
mksys "$W/plainroot" plain-system
mksys "$W/cryptroot" crypt-system
mksys "$W/noinitroot" noinit-system; rm "$W/noinitroot/sbin/init"

# the initramfs as a directory (the same entries as build.sh's list)
mkdir -p "$W/ir/dev" "$W/ir/proc" "$W/ir/sys" "$W/ir/newroot" "$W/ir/bootarea"
cp "$W/init" "$W/ir/init"

loop() { local l; l=$(sudo losetup --find --show "$1"); LOOPS+=("$l"); echo "$l"; }

# plain slot images
mkfs.ext4 -q -F -d "$W/plainroot" "$W/plain.img" 64M
mkfs.ext4 -q -F -d "$W/noinitroot" "$W/noinit.img" 16M

# encrypted slot: 32 MiB boot area (65536 sectors) + 160 MiB dm-crypt
BOOT=65536 TOTAL=393216 CSECT=$((393216 - 65536))
truncate -s $((TOTAL * 512)) "$W/crypt.img"
head -c 64 /dev/urandom | od -An -tx1 | tr -d ' \n' > "$W/key.hex"
head -c 64 /dev/urandom | od -An -tx1 | tr -d ' \n' > "$W/wrongkey.hex"
L=$(loop "$W/crypt.img")
sudo "$W/init" open omk-t-root "$L" "$BOOT" "$CSECT" 4096 aes-xts-plain64 64 "$W/key.hex" >/dev/null
sudo mkfs.ext4 -q -F -b 4096 -d "$W/cryptroot" /dev/omk-t-root
FSUUID=$(sudo "$W/init" fs-uuid /dev/omk-t-root)
sudo "$W/init" remove omk-t-root
sudo losetup -d "$L"; LOOPS=()

mkboot() {   # keyfile uuid version [cipher] -> writes the boot area into crypt.img
  rm -rf "${W:?}/boot"; mkdir -p "$W/boot/boot" "$W/boot/omarkable"
  echo "not a kernel" > "$W/boot/boot/fitImage"
  {
    echo "# test"
    echo "OMK_CRYPT_VERSION=$3"
    echo "OMK_CRYPT_CIPHER=${4:-aes-xts-plain64}"
    echo "OMK_CRYPT_KEY_BYTES=64"
    echo "OMK_CRYPT_SECTOR_SIZE=4096"
    echo "OMK_CRYPT_OFFSET=$BOOT"
    echo "OMK_CRYPT_SECTORS=$CSECT"
    echo "OMK_CRYPT_FS_UUID=$2"
    echo "OMK_CRYPT_BLOB=$(cat "$1")"
  } > "$W/boot/omarkable/crypt.env"
  rm -f "$W/boot.img"; mkfs.ext4 -q -F -d "$W/boot" "$W/boot.img" 32M
  dd if="$W/boot.img" of="$W/crypt.img" bs=1M conv=notrunc status=none
}

run_cmdline() {   # kernel command line -> output of PID 1 in a fresh PID + mount namespace, exit status in $W/rc
  local rc=0
  echo "$1" > "$W/ir/omk-test-cmdline"
  cp "$W/init" "$W/ir/init"   # switch_root unlinks /init (it frees the initramfs copy on a tablet)
  # timeout -k and --kill-child: unshare ignores SIGTERM while it waits, and PID 1 of the new
  # namespace takes only SIGKILL from outside, so a hanging /init is killed, not waited for forever.
  # The environment the kernel hands to init (HOME, TERM, unknown name=value words) must reach the
  # system's init unchanged: OMK_ENVTEST stands for them.
  # shellcheck disable=SC2024  # the output file is ours on purpose
  sudo timeout -k 5 30 unshare --pid --fork --kill-child --mount --propagation private env -i OMK_ENVTEST=kept TERM=linux "$CHROOT" "$W/ir" /init firstarg > "$W/out" 2>&1 || rc=$?
  echo "$rc" > "$W/rc"
}
run_init() {   # image -> run_cmdline with root= on a loop device of it, as U-Boot words it
  local l; l=$(loop "$1")
  run_cmdline "root=$l rootwait=3 ro rootfstype=ext4"
  sudo losetup -d "$l" 2>/dev/null || true
}

# 1. plain slot: started exactly as the kernel would, argv passed on
run_init "$W/plain.img"
if grep -q 'REACHED pid=1 id=plain-system argv0=/sbin/init argv1=firstarg env=kept' "$W/out"; then ok "plain slot reaches its /sbin/init as PID 1, argv and environment passed on"; else bad "plain slot: $(cat "$W/out")"; fi
if grep -q 'omk-cryptinit:' "$W/out"; then bad "plain slot: /init printed something: $(cat "$W/out")"; else ok "plain slot: /init silent, as the kernel was"; fi

# 2. encrypted slot
mkboot "$W/key.hex" "$FSUUID" 1
run_init "$W/crypt.img"
if grep -q 'REACHED pid=1 id=crypt-system argv0=/sbin/init argv1=firstarg env=kept' "$W/out"; then ok "encrypted slot unlocked, switched, /sbin/init is PID 1"; else bad "encrypted slot: $(cat "$W/out")"; fi
grep -q 'system unlocked by this chip in' "$W/out" && ok "unlock time logged: $(grep -o 'in [0-9]* ms' "$W/out")" || bad "no unlock line"
t=$(sudo dmsetup table omk-root 2>/dev/null || true)
case $t in *" crypt aes-xts-plain64 :64:user:omk:omk-root 0 "*" $BOOT 1 sector_size:4096"*) ok "omk-root table: crypt, key by name only, sector_size 4096" ;; *) bad "omk-root table: $t" ;; esac
case $t in *[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]*) bad "a raw key shows in the table" ;; *) ok "no raw key in the table" ;; esac
b=$(sudo dmsetup table omk-boot 2>/dev/null || true); bi=$(sudo dmsetup info omk-boot 2>/dev/null | grep -ci 'read-only' || true)
case $b in "0 $BOOT linear "*" 0") [ "$bi" = 1 ] && ok "omk-boot: linear over the boot area, read-only" || bad "omk-boot not read-only" ;; *) bad "omk-boot table: $b" ;; esac
sudo dmsetup remove omk-root || true; sudo dmsetup remove omk-boot || true; sudo rm -f /dev/omk-root /dev/omk-boot

# 3. wrong key: refused before anything starts, the crypt mapping removed again
mkboot "$W/wrongkey.hex" "$FSUUID" 1
run_init "$W/crypt.img"
if [ "$(cat "$W/rc")" = 99 ] && grep -q 'no ext4 with the recorded UUID' "$W/out" && ! grep -q REACHED "$W/out"; then ok "wrong key: refused (exit 99), nothing started"; else bad "wrong key: rc=$(cat "$W/rc") $(cat "$W/out")"; fi
sudo dmsetup info omk-root >/dev/null 2>&1 && bad "wrong key left omk-root mapped" || ok "wrong key: omk-root not left behind"
sudo dmsetup remove omk-boot 2>/dev/null || true; sudo rm -f /dev/omk-root /dev/omk-boot

# 4. invalid crypt.env (unknown version)
mkboot "$W/key.hex" "$FSUUID" 7
run_init "$W/crypt.img"
if [ "$(cat "$W/rc")" = 99 ] && grep -q 'crypt.env in the boot area is not valid' "$W/out"; then ok "invalid crypt.env: refused"; else bad "invalid crypt.env: rc=$(cat "$W/rc") $(cat "$W/out")"; fi

# 4b. a cipher outside the allow-list (a weaker or null cipher written into the boot area)
mkboot "$W/key.hex" "$FSUUID" 1 "aes-cbc-plain64"
run_init "$W/crypt.img"
if [ "$(cat "$W/rc")" = 99 ] && grep -q 'is not one this build accepts' "$W/out" && ! grep -q REACHED "$W/out"; then ok "cipher outside the allow-list: refused"; else bad "cipher outside the allow-list: rc=$(cat "$W/rc") $(cat "$W/out")"; fi
sudo dmsetup remove omk-root 2>/dev/null || true; sudo dmsetup remove omk-boot 2>/dev/null || true

# 5. the right key but crypt.env names another filesystem
mkboot "$W/key.hex" "00000000-1111-2222-3333-444444444444" 1
run_init "$W/crypt.img"
if [ "$(cat "$W/rc")" = 99 ] && grep -q 'recorded UUID' "$W/out"; then ok "UUID mismatch: refused"; else bad "UUID mismatch: rc=$(cat "$W/rc") $(cat "$W/out")"; fi
sudo dmsetup remove omk-boot 2>/dev/null || true

# 6. a plain slot without /sbin/init: refused, not a hang or a shell
run_init "$W/noinit.img"
if [ "$(cat "$W/rc")" = 99 ] && grep -q 'the system has no /sbin/init' "$W/out" && ! grep -q REACHED "$W/out"; then ok "no /sbin/init: refused (exit 99)"; else bad "no /sbin/init: rc=$(cat "$W/rc") $(cat "$W/out")"; fi

# 7. the root partition never appears: /init gives up after its bounded wait (10 s here), not never
n=0; while [ -e "/dev/loop$((200 + n))" ]; do n=$((n + 1)); done
t0=$(date +%s); run_cmdline "root=/dev/loop$((200 + n)) rootwait=3 ro rootfstype=ext4"; t1=$(date +%s)
if [ "$(cat "$W/rc")" = 99 ] && grep -q 'the root partition did not appear' "$W/out" && [ $((t1 - t0)) -lt 25 ]; then ok "root never appears: refused after $((t1 - t0)) s (exit 99)"; else bad "root never appears: rc=$(cat "$W/rc") $((t1 - t0)) s $(cat "$W/out")"; fi

# 8. no root= on the command line at all
run_cmdline "console=ttymxc1,115200 ro"
if [ "$(cat "$W/rc")" = 99 ] && grep -q 'no root=' "$W/out"; then ok "no root=: refused (exit 99)"; else bad "no root=: rc=$(cat "$W/rc") $(cat "$W/out")"; fi

echo "RESULT pass=$pass fail=$fail"
[ "$fail" = 0 ]
