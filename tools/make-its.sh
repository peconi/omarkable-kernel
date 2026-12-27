#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# make-its.sh DESCRIPTION IMAGE DTB_C DTB_D DTB_E DTB_F > file.its
#
# Writes a FIT source with the same layout and the same names as reMarkable's ferrari.its: one
# kernel (loaded and entered at 0x40600000), one device tree per PCB revision C to F, and one
# configuration per revision named conf-freescale_ferrari-rev-<rev>.dtb, the name reMarkable's
# U-Boot builds from the PCB revision it reads (include/configs/ferrari.h, KERNEL_DEVICE_TREE)
# and boots with "bootm ${loadaddr}#${fit_config}". Default configuration: rev F.
set -euo pipefail
[ $# -eq 6 ] || { sed -n '3,4p' "$0" >&2; exit 2; }
desc=$1 image=$2
shift 2
for f in "$image" "$@"; do [ -f "$f" ] || { echo "make-its: missing $f" >&2; exit 1; }; done

printf '/dts-v1/;\n\n/ {\n\tdescription = "%s";\n\t#address-cells = <1>;\n\n\timages {\n' "$desc"
printf '\t\tkernel-1 {\n\t\t\tdescription = "Linux kernel";\n\t\t\tdata = /incbin/("%s");\n' "$image"
printf '\t\t\ttype = "kernel";\n\t\t\tarch = "arm64";\n\t\t\tos = "linux";\n\t\t\tcompression = "none";\n'
printf '\t\t\tload = <0x40600000>;\n\t\t\tentry = <0x40600000>;\n\n\t\t\thash-1 {\n\t\t\t\talgo = "sha256";\n\t\t\t};\n\t\t};\n'
for rev in c d e f; do
  dtb=$1; shift
  printf '\n\t\tfdt-freescale_ferrari-rev-%s.dtb {\n\t\t\tdescription = "Flattened Device Tree blob";\n' "$rev"
  printf '\t\t\tdata = /incbin/("%s");\n\t\t\ttype = "flat_dt";\n\t\t\tarch = "arm64";\n\t\t\tcompression = "none";\n' "$dtb"
  printf '\n\t\t\thash-1 {\n\t\t\t\talgo = "sha256";\n\t\t\t};\n\t\t};\n'
done
printf '\t};\n\n\tconfigurations {\n\t\tdefault = "conf-freescale_ferrari-rev-f.dtb";\n'
for rev in c d e f; do
  printf '\n\t\tconf-freescale_ferrari-rev-%s.dtb {\n\t\t\tdescription = "0 Linux kernel, FDT blob";\n' "$rev"
  printf '\t\t\tkernel = "kernel-1";\n\t\t\tfdt = "fdt-freescale_ferrari-rev-%s.dtb";\n' "$rev"
  printf '\n\t\t\thash-1 {\n\t\t\t\talgo = "sha256";\n\t\t\t};\n\t\t};\n'
done
printf '\t};\n};\n'
