#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fit modules built from reMarkable's source to the STOCK kernel's symbol CRCs and sort them.

  modcrc.py --kernel-crcs FILE [--stock-modules DIR] --symvers NEW --stock-symvers OLD
            --stock-order ORDER --vermagic STRING --out OUTDIR MODULE.ko...
  modcrc.py --dump-exports MODULE.ko      the CRCs a module exports ("0xCRC<TAB>name")

Why: the stock kernel has CONFIG_MODVERSIONS, so it refuses a module whose recorded CRC for a
symbol differs from its own. Built with another compiler than reMarkable's, about a quarter of the
CRCs differ although the declarations are identical (compiler-dependent attribute macros change
what genksyms hashes; omarkable spikes/omarchy-native/README.md). The right CRC is the stock
build's own, taken from:

  FILE   "0xCRC name" per line: every symbol the stock kernel image exports, read from the booted
         Image (tools/kcrc.py IMAGE KALLSYMS dump, tools/stock-abi.sh).
  DIR    optional: a copy of the tablet's /lib/modules/<release>. Each stock module's __crc_*
         symbols give the CRCs of what it exports, and its __versions the CRCs the stock build
         used for what it imports: together the symbols exported by stock modules (usbcore,
         bluetooth, chacha-neon, ...).

Each import of each MODULE is then one of:
  set           exported by another module of this set (same build, CRCs already consistent)
  vmlinux       exported by the stock kernel image: CRC set to FILE's value
  stock-module  exported by a stock module, CRC known from DIR: CRC set to that value
  pending       exported by a stock module whose CRC is not known (no DIR, or no stock module
                imports it): the module cannot be proven loadable yet
  unresolved    exported by nothing the stock kernel has

A module is READY when its vermagic is the stock kernel's, every import is set, vmlinux or
stock-module, and every module it depends on is a stock module or READY itself. Ready modules go
to OUTDIR/ready, the rest to OUTDIR/pending or OUTDIR/unresolved; OUTDIR/manifest.tsv lists every
import class per module and OUTDIR/load-order.txt the order to load the ready ones.
Nothing is loaded anywhere: this only reads and rewrites files.
"""
import argparse
import gzip
import lzma
import os
import struct
import subprocess
import sys

EM_AARCH64 = 183


def sections(data):
    if data[:4] != b'\x7fELF' or data[4] != 2 or data[5] != 1:
        raise ValueError('not a 64-bit little-endian ELF file')
    machine, = struct.unpack_from('<H', data, 0x12)
    shoff, = struct.unpack_from('<Q', data, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x3a)

    def sh(i):
        return struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize)
    strtab = sh(shstrndx)
    out = {}
    for i in range(shnum):
        h = sh(i)
        name_off = strtab[4] + h[0]
        name = data[name_off:data.index(b'\0', name_off)].decode()
        out[name] = (h[4], h[5])  # file offset, size
    return machine, out


def export_crcs(data):
    """CRCs of the symbols a module EXPORTS: modpost emits one __crc_<symbol> per export into
    __kcrctab, and --strip-debug (INSTALL_MOD_STRIP) keeps those symbols."""
    shoff, = struct.unpack_from('<Q', data, 0x28)
    shentsize, shnum, _ = struct.unpack_from('<HHH', data, 0x3a)
    hdrs = [struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize) for i in range(shnum)]
    out = {}
    for h in hdrs:
        if h[1] != 2:  # SHT_SYMTAB
            continue
        stroff = hdrs[h[6]][4]
        for e in range(h[4], h[4] + h[5], 24):
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from('<IBBHQQ', data, e)
            name = data[stroff + st_name:data.index(b'\0', stroff + st_name)].decode(errors='replace')
            if name.startswith('__crc_') and 0 < st_shndx < len(hdrs):
                out[name[6:]], = struct.unpack_from('<I', data, hdrs[st_shndx][4] + st_value)
    return out


def versions(data, secs):
    if '__versions' not in secs:
        return []
    off, size = secs['__versions']
    out = []
    for e in range(off, off + size, 64):
        crc, = struct.unpack_from('<Q', data, e)
        name = bytes(data[e + 8:e + 64]).split(b'\0')[0].decode()
        out.append((e, name, crc))
    return out


def modinfo(data, secs):
    off, size = secs.get('.modinfo', (0, 0))
    info = {}
    for item in bytes(data[off:off + size]).split(b'\0'):
        if b'=' in item:
            k, v = item.decode(errors='replace').split('=', 1)
            info.setdefault(k, v)
    return info


def norm(name):
    return name.replace('-', '_')


def read_module(path):
    if path.endswith('.zst'):
        return subprocess.run(['zstd', '-dcq', path], check=True, capture_output=True).stdout
    if path.endswith('.xz'):
        return lzma.open(path).read()
    if path.endswith('.gz'):
        return gzip.open(path).read()
    return open(path, 'rb').read()


def load_kernel_crcs(path):
    crcs = {}
    for line in open(path):
        parts = line.split()
        if len(parts) == 2 and parts[0].startswith('0x'):
            crcs[parts[1]] = int(parts[0], 16)
    if not crcs:
        sys.exit('modcrc: %s holds no "0xCRC name" lines' % path)
    return crcs


def load_stock_module_crcs(top):
    crcs, conflicts, n = {}, set(), 0
    for root, _, files in os.walk(top):
        for f in files:
            if not any(f.endswith(s) for s in ('.ko', '.ko.zst', '.ko.xz', '.ko.gz')):
                continue
            data = read_module(os.path.join(root, f))
            _, secs = sections(data)
            n += 1
            pairs = [(name, crc) for _, name, crc in versions(data, secs)]
            pairs += list(export_crcs(data).items())
            for name, crc in pairs:
                if name in crcs and crcs[name] != crc:
                    conflicts.add(name)
                crcs[name] = crc
    for name in conflicts:
        del crcs[name]
    return crcs, n, len(conflicts)


def load_symvers(path):
    out = {}
    for line in open(path):
        parts = line.rstrip('\n').split('\t')
        if len(parts) >= 3:
            out[parts[1]] = (int(parts[0], 16), parts[2])
    return out


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--dump-exports':
        for name, crc in sorted(export_crcs(read_module(sys.argv[2])).items()):
            print('0x%08x\t%s' % (crc, name))
        return
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--kernel-crcs', required=True)
    ap.add_argument('--stock-modules')
    ap.add_argument('--symvers', required=True)
    ap.add_argument('--stock-symvers', required=True)
    ap.add_argument('--stock-order', required=True)
    ap.add_argument('--vermagic', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('modules', nargs='+')
    a = ap.parse_args()

    kcrc = load_kernel_crcs(a.kernel_crcs)
    if a.stock_modules:
        mcrc, nmods, nconf = load_stock_module_crcs(a.stock_modules)
        print('modcrc: %d stock modules read, %d symbol CRCs, %d conflicting dropped' % (nmods, len(mcrc), nconf))
    else:
        mcrc = {}
        print('modcrc: no stock modules given; imports from stock modules stay pending')
    new = load_symvers(a.symvers)
    old = load_symvers(a.stock_symvers)
    stock_mods = {norm(os.path.basename(l.strip()).rsplit('.', 1)[0]) for l in open(a.stock_order) if l.strip()}

    mods = {}
    for path in a.modules:
        data = bytearray(open(path, 'rb').read())
        machine, secs = sections(data)
        info = modinfo(data, secs)
        name = norm(info.get('name', os.path.basename(path)[:-3]))
        mods[name] = dict(path=path, data=data, secs=secs, info=info, machine=machine)

    rows = {}
    for name, m in sorted(mods.items()):
        counts = dict(set=0, vmlinux=0, vmlinux_fixed=0, stock_module=0, pending=0, unresolved=0)
        notes = []
        for off, sym, crc in versions(m['data'], m['secs']):
            exporter = new.get(sym, (None, None))[1]
            if exporter and exporter != 'vmlinux' and norm(os.path.basename(exporter)) in mods:
                counts['set'] += 1
            elif sym in kcrc:
                counts['vmlinux'] += 1
                if kcrc[sym] != crc:
                    struct.pack_into('<Q', m['data'], off, kcrc[sym])
                    counts['vmlinux_fixed'] += 1
            elif sym in mcrc:
                counts['stock_module'] += 1
                if mcrc[sym] != crc:
                    struct.pack_into('<Q', m['data'], off, mcrc[sym])
            elif old.get(sym, (None, None))[1] not in (None, 'vmlinux'):
                counts['pending'] += 1
                notes.append('%s<-%s' % (sym, os.path.basename(old[sym][1])))
            else:
                counts['unresolved'] += 1
                notes.append('%s<-?' % sym)
        deps = [norm(d) for d in m['info'].get('depends', '').split(',') if d]
        bad = []
        if m['machine'] != EM_AARCH64:
            bad.append('not aarch64')
        if m['info'].get('vermagic', '').strip() != a.vermagic.strip():
            bad.append('vermagic "%s"' % m['info'].get('vermagic', ''))
        for d in deps:
            if d not in mods and d not in stock_mods:
                bad.append('depends on %s, which neither the set nor the stock kernel has' % d)
        rows[name] = dict(counts=counts, deps=deps, bad=bad, notes=notes)

    status = {}
    for name, r in rows.items():
        c = r['counts']
        status[name] = 'unresolved' if (r['bad'] or c['unresolved']) else ('pending' if c['pending'] else 'ready')
    changed = True
    while changed:  # a module waiting on a set module that is not ready is not ready either
        changed = False
        for name, r in rows.items():
            if status[name] != 'ready':
                continue
            for d in r['deps']:
                if d in mods and status[d] != 'ready':
                    status[name] = 'pending' if status[d] == 'pending' else 'unresolved'
                    r['notes'].append('needs %s (%s)' % (d, status[d]))
                    changed = True
                    break

    for sub in ('ready', 'pending', 'unresolved'):
        os.makedirs(os.path.join(a.out, sub), exist_ok=True)
    for name, m in mods.items():
        dst = os.path.join(a.out, status[name], os.path.basename(m['path']))
        open(dst, 'wb').write(m['data'])

    with open(os.path.join(a.out, 'manifest.tsv'), 'w') as f:
        f.write('module\tstatus\timports\tset\tvmlinux\tvmlinux_crc_fixed\tstock_module\tpending\tunresolved\tdepends\tnotes\n')
        for name in sorted(rows):
            r, c = rows[name], rows[name]['counts']
            total = c['set'] + c['vmlinux'] + c['stock_module'] + c['pending'] + c['unresolved']
            f.write('\t'.join(map(str, [name, status[name], total, c['set'], c['vmlinux'], c['vmlinux_fixed'],
                                        c['stock_module'], c['pending'], c['unresolved'],
                                        ','.join(r['deps']) or '-', '; '.join(r['bad'] + r['notes']) or '-'])) + '\n')

    order, seen = [], set()

    def visit(n):
        if n in seen:
            return
        seen.add(n)
        for d in rows[n]['deps']:
            if d in mods:
                visit(d)
            elif ('stock ' + d) not in order:
                order.append('stock ' + d)
        order.append(n)
    for n in sorted(n for n in rows if status[n] == 'ready'):
        visit(n)
    with open(os.path.join(a.out, 'load-order.txt'), 'w') as f:
        f.write('# Load order for the ready modules ("stock NAME": modprobe the stock module first).\n')
        f.write('# What has been loaded on a tablet, and how to load these safely: docs/testing.md.\n')
        for n in order:
            f.write(n + ('' if n.startswith('stock ') else '.ko') + '\n')

    n = {s: sum(1 for v in status.values() if v == s) for s in ('ready', 'pending', 'unresolved')}
    fixed = sum(r['counts']['vmlinux_fixed'] for r in rows.values())
    print('modcrc: %d modules: %d ready, %d pending, %d unresolved; %d kernel CRCs rewritten'
          % (len(mods), n['ready'], n['pending'], n['unresolved'], fixed))
    for name in sorted(rows):
        if status[name] != 'ready':
            print('modcrc:   %s %s: %s' % (status[name], name, '; '.join(rows[name]['bad'] + rows[name]['notes'][:6])))


main()
