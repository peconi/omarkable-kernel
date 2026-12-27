#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read the running kernel's export CRCs out of its own Image and fix a module's __versions.

  kcrc.py IMAGE KALLSYMS dump              print "crc name" for every exported symbol
  kcrc.py IMAGE KALLSYMS fix MODULE.ko...  rewrite each import's CRC to the kernel's value

Why: CONFIG_MODVERSIONS makes the kernel refuse a module whose recorded CRC for a symbol differs
from the kernel's own. A module cross-built from reMarkable's published source with another
compiler gets the same CRCs for nearly every symbol (99 of 100 imports of zram.ko matched), but
not all (_printk differed: compiler-dependent attribute macros change what genksyms hashes).
The declarations are the same source, so the right CRC is the kernel's, read here from:
  IMAGE     the uncompressed arm64 Image the tablet booted (from its /boot/fitImage)
  KALLSYMS  a copy of the tablet's /proc/kallsyms (root), for the section bounds and _stext
Layout (6.12, arm64, CONFIG_HAVE_ARCH_PREL32_RELOCATIONS): __ksymtab and __ksymtab_gpl hold
12-byte entries {s32 value, s32 name, s32 namespace}, offsets relative to each field; __kcrctab
and __kcrctab_gpl hold one u32 per entry, in the same order. The Image starts at _text, 64 KiB
before _stext. A module's __versions holds 64-byte {unsigned long crc; char name[56]} entries.
"""
import struct
import sys


def load_syms(path):
    syms = {}
    for line in open(path):
        parts = line.split()
        if len(parts) >= 3:
            syms[parts[2]] = int(parts[0], 16)
    return syms


def kernel_crcs(image_path, kallsyms_path):
    img = open(image_path, 'rb').read()
    s = load_syms(kallsyms_path)
    text = s['_stext'] - 0x10000
    if img[0x38:0x3c] != b'ARM\x64':
        sys.exit('kcrc: not an arm64 Image (no ARM\\x64 magic at 0x38)')

    def at(addr, n):
        off = addr - text
        return img[off:off + n]

    def cstr(addr):
        off = addr - text
        return img[off:img.index(b'\0', off)].decode()

    out = {}
    for tab, crc in (('__ksymtab', '__kcrctab'), ('__ksymtab_gpl', '__kcrctab_gpl')):
        start, stop = s['__start_' + tab], s['__stop_' + tab]
        cstart, cstop = s['__start_' + crc], s['__stop_' + crc]
        n = (stop - start) // 12
        if n != (cstop - cstart) // 4:
            sys.exit('kcrc: %s has %d entries but %s has %d' % (tab, n, crc, (cstop - cstart) // 4))
        for i in range(n):
            e = start + 12 * i
            _, name_off, _ = struct.unpack('<iii', at(e, 12))
            name = cstr(e + 4 + name_off)
            out[name] = struct.unpack('<I', at(cstart + 4 * i, 4))[0]
    return out


def versions_section(data):
    # ELF64 little-endian section headers; find __versions.
    shoff, = struct.unpack_from('<Q', data, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x3a)
    def sh(i):
        return struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize)
    strtab = sh(shstrndx)
    for i in range(shnum):
        h = sh(i)
        name_off = strtab[4] + h[0]
        name = data[name_off:data.index(b'\0', name_off)].decode()
        if name == '__versions':
            return h[4], h[5]
    sys.exit('kcrc: no __versions section')


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    crcs = kernel_crcs(sys.argv[1], sys.argv[2])
    if sys.argv[3] == 'dump':
        for name in sorted(crcs):
            print('0x%08x %s' % (crcs[name], name))
        return
    for mod in sys.argv[4:]:
        data = bytearray(open(mod, 'rb').read())
        off, size = versions_section(data)
        fixed = same = missing = 0
        for e in range(off, off + size, 64):
            crc, = struct.unpack_from('<Q', data, e)
            name = bytes(data[e + 8:e + 64]).split(b'\0')[0].decode()
            if name not in crcs:
                missing += 1
                print('%s: %s is not exported by the kernel (a module export?)' % (mod, name))
            elif crcs[name] != crc:
                print('%s: %s 0x%08x -> 0x%08x' % (mod, name, crc, crcs[name]))
                struct.pack_into('<Q', data, e, crcs[name])
                fixed += 1
            else:
                same += 1
        open(mod, 'wb').write(data)
        print('%s: %d imports match, %d fixed, %d not in the kernel' % (mod, same, fixed, missing))


main()
