#!/bin/bash
# SPDX-License-Identifier: MIT
# ocotp-variant.sh: read (never write) the i.MX 8M Mini variant fuse word through omarkable's
# read-only OCOTP nvmem device, and decode it the way U-Boot's get_cpu_variant_type() does
# (arch/arm/mach-imx/imx8m/soc.c, reMarkable u-boot 3.29.1.0): TESTER4 = OCOTP register 0x450,
# nvmem byte offset (0x450 - 0x400) / 0x10 * 4 = 0x14. Prints no serial number or unique ID.
set -euo pipefail
N=/sys/bus/nvmem/devices/imx-ocotp0
F=$N/nvmem
echo "kernel: $(uname -r)"
[ -r "$F" ] || { echo "no $F (needs omarkable's kernel with NVMEM_SYSFS)"; exit 1; }
echo "nvmem file: $(stat -c '%A %s bytes' "$F"); force_ro attribute: $(cat "$N/force_ro" 2>/dev/null || echo "none (no write operation)")"
if grep -q ' imx_ocotp_write$' /proc/kallsyms; then echo "imx_ocotp_write: PRESENT in the running kernel"; else echo "imx_ocotp_write: absent from the running kernel (no fuse write path)"; fi
word() { # byte offset -> 32-bit little-endian word, read only
  od -A n -t x4 -j "$1" -N 4 "$F" | tr -d ' \n'
}
# Positive control for the offset mapping: TESTER0/TESTER1 (0x410/0x420, nvmem 0x4/0x8) are the
# unique ID that soc-imx8m prints as /sys/devices/soc0/serial_number ("%016llX", high word first).
uid=$(printf '%s%s' "$(word 8)" "$(word 4)" | tr 'a-f' 'A-F')
if [ "$uid" = "$(cat /sys/devices/soc0/serial_number)" ]; then echo "offset mapping: words 0x4/0x8 equal soc0/serial_number (match; value not printed)"; else echo "offset mapping: MISMATCH with soc0/serial_number"; exit 1; fi
t4=$(word 20)
v=$((16#$t4))
echo "TESTER4 (OCOTP 0x450, nvmem 0x14): 0x$t4"
echo "  bits 1:0 (core count) = $((v & 0x3))   bits 20:18 (Lite: video engine fused off) = $(((v >> 18) & 0x7))"
case $((v & 0x3)) in
  2) cores=Dual ;;
  3) cores=Solo ;;
  *) cores=Quad ;;
esac
if [ $((v & 0x1c0000)) -ne 0 ]; then lite=Lite; else lite=; fi
echo "U-Boot's decoding: i.MX 8M Mini ${cores}${lite}   (nproc: $(nproc))"
echo "for reference: TESTER3 (0x440, nvmem 0x10, speed grade field) = 0x$(word 16)"
