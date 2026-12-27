#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# mutants.sh: proves that initramfs/test-init-host.sh can go red. Runs the test once on the real
# omk-cryptinit.c (it must pass every case), then once per mutant: a copy of the source with one
# deliberate defect, given to the test through OMK_CRYPTINIT_SRC. A mutant counts as killed only
# when the test reports a FAIL line (the baseline has none); a mutant that does not compile or a
# test that dies without a RESULT line is an error of this script, not a kill. Linux, sudo (as the
# test). Writes nothing outside a scratch directory.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/omk-mutants.XXXXXX")
trap 'rm -rf "$W"' EXIT INT TERM

# id@what it breaks@exact text in omk-cryptinit.c (\n: a line break)@replacement; the text must occur once
MUTANTS=$(cat <<'EOF'
uuid@the ext4 UUID check after the unlock@	if (ext4_uuid(node, uuid, sizeof(uuid)) < 0 || strcmp(uuid, e.fs_uuid)) {@	if (ext4_uuid(node, uuid, sizeof(uuid)) < 0) {
plain@a plain slot treated as an error@		switch_root(argv);\n\n	if (parse_env@		fail_reboot("plain");\n\n	if (parse_env
sector@sector_size dropped from the dm-crypt table@ 1 sector_size:%llu", cipher, kbytes, desc, dev, off, ssz);@", cipher, kbytes, desc, dev, off);
argv@the kernel's arguments not passed to the system's init@	execv("/sbin/init", argv);@	{ char *a[] = { "/sbin/init", NULL }; execv("/sbin/init", a); }
env@the kernel's environment not passed to the system's init@	execv("/sbin/init", argv);@	execve("/sbin/init", argv, (char *[]){ NULL });
leftover@a refused unlock leaves omk-root mapped@		dm_remove("omk-root");\n		fail_reboot("the unlocked area@		fail_reboot("the unlocked area
bootrw@the boot area mapped writable@open_linear("omk-boot", root, 0, e.offset, 1, bnode@open_linear("omk-boot", root, 0, e.offset, 0, bnode
wait@the wait for the root partition unbounded@	for (int i = 0; i < secs * 10; i++) {@	for (int i = 0; i < secs * 1000000; i++) {
noinit@no check for the system's /sbin/init@	if (stat(NEWROOT "/sbin/init", &st) < 0 && lstat(NEWROOT "/sbin/init", &st) < 0)\n		fail_reboot("the system has no /sbin/init");\n@	if (lstat(NEWROOT "/omk-never-there", &st) == 0)\n		fail_reboot("never");\n
cipher@the cipher allow-list removed@	if (strcmp(e->cipher, "aes-xts-plain64") && strcmp(e->cipher, "capi:xts(aes)-plain64")) {@	if (0) {
version@any crypt.env version accepted@	if (e->version != 1) {@	if (0) {
EOF
)

run() {   # source label -> FAIL lines in $W/label.fails, the RESULT line on stdout
  OMK_CRYPTINIT_SRC=$1 bash "$here/test-init-host.sh" > "$W/$2.log" 2>&1 || true
  grep '^FAIL' "$W/$2.log" > "$W/$2.fails" || true
  grep '^RESULT' "$W/$2.log" || { echo "ERROR $2: the test gave no RESULT line:"; tail -5 "$W/$2.log"; return 1; }
}

echo "baseline:"
run "$here/omk-cryptinit.c" baseline
[ ! -s "$W/baseline.fails" ] || { cat "$W/baseline.fails"; echo "baseline is not green: no mutant can be judged"; exit 1; }

killed=0 survived=0 errors=0 total=0
while IFS='@' read -r id what old new; do
  [ -n "$id" ] || continue
  total=$((total + 1))
  if ! python3 - "$here/omk-cryptinit.c" "$W/$id.c" "$old" "$new" <<'PY'
import sys
src, dst, old, new = sys.argv[1], sys.argv[2], sys.argv[3].replace("\\n", "\n"), sys.argv[4].replace("\\n", "\n")
s = open(src).read()
n = s.count(old)
if n != 1:
    sys.exit(f"anchor found {n} times")
open(dst, "w").write(s.replace(old, new))
PY
  then echo "ERROR $id: the mutant does not apply"; errors=$((errors + 1)); continue; fi
  if ! r=$(run "$W/$id.c" "$id"); then echo "$r"; errors=$((errors + 1)); continue; fi
  if [ -s "$W/$id.fails" ]; then
    killed=$((killed + 1)); echo "KILLED   $id ($what): $(head -1 "$W/$id.fails" | cut -c1-110)"
  else
    survived=$((survived + 1)); echo "SURVIVED $id ($what): $r"
  fi
done <<< "$MUTANTS"
echo "MUTANTS total=$total killed=$killed survived=$survived errors=$errors"
[ "$survived" = 0 ] && [ "$errors" = 0 ]
