# AGENTS.md: omarkable-kernel

The guide for coding agents and contributors, in the [agents.md](https://agents.md) format. The human version is [README.md](README.md); [docs/testing.md](docs/testing.md) and [docs/build-log.md](docs/build-log.md) hold the procedures and the record.

**Keep this file current: update it in the same commit as any change to the layout, the commands or the rules below.** Every command listed here must run as written.

## What this is

The Linux kernel for [omarkable](https://github.com/peconi/omarkable) on the reMarkable Paper Pro (codename `ferrari`), built from reMarkable's own published source for one pinned release (OS 3.29.1.0, kernel 6.12.49, `source/pin.env`).
This repository holds only what omarkable adds: the source pin, config fragments, two device-tree variants, numbered patches, the initramfs program and the build scripts. It builds `fitImage` (plus `-gpu` and `-vpu-probe` variants) with a built-in initramfs, a modules tarball, the static `omk-cryptinit`, and a set of extra drivers for the **stock** kernel so light mode can use them.
GPL-2.0-only for everything that becomes part of the kernel (patches, config fragments, device trees); MIT for the scripts and for `initramfs/omk-cryptinit.c`, a userspace program (`LICENSE`, `LICENSES/`).

## Hard rules

1. **Never build on a Mac.** Build only on a Linux host (x86_64 or arm64; Ubuntu 24.04 tested) with the aarch64 cross toolchain. macOS has neither the GNU toolchain nor a case-sensitive filesystem by default, and the kernel tree needs both. Syntax checks and lint (below) are fine anywhere. On a shared build host, keep the defaults: `build.sh` drops to `-j4` under `nice -n 19` when the machine is busy (`JOBS=`, `NICE=`).
2. **Never commit reMarkable's binaries or anything read off a tablet.** `abi/` (the stock kernel's CRCs and module tree, written by `tools/stock-abi.sh`) is gitignored and never committed or published. Build outputs go outside the repository (`~/omarkable-build/` by default); never commit `fitImage`, modules or tarballs.
3. **Never write fuses.** `NVMEM_SYSFS` is on only together with `patches/0003`, which registers the OCOTP read-only and without a write operation. Never drop or weaken that patch, and never add another path to the fuse map. `tools/ocotp-variant.sh` only reads.
4. **Test kernels only in full mode, on `root_b`.** A kernel test changes only `/boot/fitImage` on `root_b`: keep `/boot/fitImage.stock`, replace the file atomically (`cp` to `fitImage.new`, `sync`, `mv`, `sync`), and follow [docs/testing.md](docs/testing.md) step by step. Never touch `root_a`, the eMMC boot partitions or the stock kernel.
5. **Keep the boot safety net.** The slot's error counter gives a new kernel exactly one attempt, and every failure must end in a reboot (`panic=2`, the hardware watchdog, the boot deadline timer, emergency mode rebooting) so the tablet falls back to the stock OS. A config change that could disable the watchdog, `panic=` or the USB network that the boot acknowledgement needs is a safety change: say so in the commit. The initramfs's `/init` (`initramfs/omk-cryptinit.c`) runs before systemd on every start: every path in it must end in starting the system or in a reboot (no shell, no prompt, every wait bounded), a plain slot must start exactly as without an initramfs, and any change to it runs `initramfs/test-init-host.sh` and `initramfs/mutants.sh` green first.
6. **Modules go next to the stock ones**, in `/lib/modules/6.12.49-omarkable-3.29.1.0`. Never extract a modules tarball with `tar -C /`: full mode's `/lib` is a symlink to `usr/lib`, and GNU tar replaces it with a directory, which removes the dynamic loader. Extract into a staging directory and `mv` the one release directory (docs/testing.md section 0).
7. **The stock-modules set never changes built-in code.** The build refuses the set unless `vmlinux` is byte-identical with and without `config/stock-modules.config`, and keeps only modules the stock config does not build (never replacements). Keep that gate. Load only modules the manifest marks `ready`.
8. **Builds stay reproducible**: `SOURCE_DATE_EPOCH` from `source/pin.env`, fixed build user and host, no module signing with a random key, fixed `LOCALVERSION`. A second clean build must give the same bytes (docs/build-log.md).
9. **Bump the pin as one change**: the submodule `source/linux-imx-rm` and every value in `source/pin.env` together (README, "Moving to a new reMarkable release").
10. **No personal data** (serial numbers, MAC addresses, IPs other than `10.11.99.1`, names, home paths) in files, logs pasted into docs or commit messages. Fuse words that identify a single unit are never recorded. **No AI attribution** in commits.
11. **A real tablet belongs to its owner.** Never type, store or guess the root password; never flash, switch slots or start reMarkable's USB recovery without the owner's explicit go-ahead. The tablet rules in the product repository's `AGENTS.md` apply here too (xochitl's start limit, the BusyBox userland, an idle stock UI dropping USB networking, different host keys per mode).

## Layout

| Path | What lives there | Doc |
| --- | --- | --- |
| `source/pin.env` | the pinned release: commit, tarball name, sha256, size, the stock and our kernel release strings, `SOURCE_DATE_EPOCH` | README, "Where the kernel source comes from" |
| `source/linux-imx-rm` | submodule: reMarkable's repository at the pinned commit (a Git LFS pointer, 16 KB) | same |
| `fetch.sh` | downloads the source tarball and accepts it only if size and sha256 match the pin and the LFS pointer | same |
| `build.sh` | the build: `fetch`, `kernel`, `fit`, `stock-modules`, `package` | README, "Building" |
| `config/omarkable.config` | omarkable's options on top of `ferrari_defconfig`; each line is checked after the merge | README, "What it builds" |
| `config/stock-modules.config` | drivers built as modules for the stock kernel | README, "How omarkable uses it" |
| `initramfs/omk-cryptinit.c` | the initramfs's only file: `/init` (a plain slot starts as before; an encrypted slot is opened with a CAAM-sealed trusted key) and the installer's tool (`new-key`, `open`, `linear`, `remove`, `fs-uuid`); built static by `build.sh initramfs` | omarkable docs/encryption-system.md; docs/testing.md section 8 |
| `initramfs/test-init-host.sh`, `initramfs/mutants.sh` | `/init` as PID 1 in a PID and mount namespace on a Linux host (plain, encrypted, every refusal), and the mutants that prove the test can fail | docs/testing.md section 8 |
| `dts/omarkable-gpu.dtsi`, `dts/omarkable-vpu-probe.dtsi` | the two device-tree variants, compiled on top of every board revision | README |
| `patches/` | `NNNN-subsystem-what.patch`, applied in name order with `patch -p1 --forward` | README, "What it builds" |
| `tests/fusb303b-pm/` | the host test of `patches/0010`: `run.sh FILE` compiles a `fusb303b.c` unchanged against `kshim.h` (a simulated workqueue on a virtual clock, the interrupt, a fake regmap and the charger) and runs `harness.c`'s sleep cases; any host with `cc` | docs/testing.md section 12 |
| `tests/max77963-behaviour/` | the host test of `patches/0011`: `run.sh FILE` compiles a `max77963-charger.c` unchanged against `kshim.h` (a fake regmap, mutexes that record their holder), probes it and runs `harness.c`'s cases under a model of the power_supply sysfs and uevent code and fusb303b's VBUS switch; any host with `cc` | docs/testing.md section 13 |
| `tools/make-its.sh` | the FIT layout reMarkable's U-Boot expects | none |
| `tools/initramfs-check.py` | reads the initramfs out of the built `Image` (`__irf_start` to `__irf_end`) and checks `/init` and the members against the build's files; `build.sh kernel` runs it | none |
| `tools/kcrc.py`, `tools/modcrc.py`, `tools/stock-abi.sh` | the stock kernel's symbol CRCs, fitting modules to them, reading them from a tablet (read-only) | README, "Building" |
| `tools/ocotp-variant.sh` | on the tablet, with this kernel: reads the variant fuse word, read-only, and decodes Quad or QuadLite | docs/testing.md section 2 |
| `docs/testing.md` | how to try a kernel safely in full mode, roll back, test the stock-modules set, and the dated results | none |
| `docs/build-log.md` | every build: sizes, checksums, checks that ran | none |
| `abi/` (ignored) | the stock kernel's CRCs and modules from the user's own tablet | never committed |

## Commands

Checks that run on any host, Mac included (expected: no output from `shellcheck`, then the two OK lines):

```sh
shellcheck -S warning build.sh fetch.sh tools/*.sh initramfs/*.sh
bash -n build.sh fetch.sh tools/*.sh initramfs/*.sh && echo bash-n OK
python3 -m py_compile tools/kcrc.py tools/modcrc.py tools/initramfs-check.py && echo py OK
```

The FUSB303B driver across a system sleep, on any host with a C compiler, against reMarkable's file from the pinned tarball with `patches/0010` applied (expected: `RESULT checks=46 failures=0`; reMarkable's file unpatched fails 9 cases):

```sh
bash tests/fusb303b-pm/run.sh PATH/TO/drivers/usb/typec/fusb303b.c
```

The MAX77963 charge behaviour, the same way, with `patches/0011` applied (expected: `RESULT checks=52 failures=0`; reMarkable's file unpatched fails 32 of 44 checks):

```sh
bash tests/max77963-behaviour/run.sh PATH/TO/drivers/power/supply/max77963-charger.c
```

The initramfs program on a Linux host (sudo, gcc with a static libc, mkfs.ext4, losetup, dmsetup, unshare; expected: `RESULT pass=15 fail=0`, then every mutant `KILLED` and `survived=0 errors=0`):

```sh
bash initramfs/test-init-host.sh
bash initramfs/mutants.sh
```

Build, on Linux only:

```sh
sudo apt install gcc-aarch64-linux-gnu libc6-dev-arm64-cross make bc bison flex libssl-dev libelf-dev kmod \
  u-boot-tools device-tree-compiler python3 zstd curl
git clone --recurse-submodules https://github.com/peconi/omarkable-kernel
cd omarkable-kernel
./build.sh                 # fetch, kernel, fit, stock-modules, package
./build.sh kernel          # one step: fetch, initramfs, kernel, fit, stock-modules or package
```

- Work files go to `~/omarkable-build/kernel-work` (`W=`), results to `~/omarkable-build/kernel-out` (`OUT=`). On 4 cores the kernel takes about 16 minutes and the stock-modules step about 15 more.
- The results include `SHA256SUMS` and `build-info.txt` (toolchain, source, the `/init` hash and the static glibc it carries). The build stops with the reason when a patch does not apply, a config line does not land, `omk-cryptinit` carries the host-test variant, or the built `Image` does not carry exactly this build's initramfs.
- The stock-modules step runs only with the stock kernel's CRCs, read read-only from the user's own tablet:

```sh
tools/stock-abi.sh root@10.11.99.1
STOCK_CRCS=abi/6.12.49+git-imx8mm-ferrari-geadc2c7b4701/kernel.crc \
STOCK_MODULES=abi/6.12.49+git-imx8mm-ferrari-geadc2c7b4701/modules ./build.sh
```

- Starting a long build on a remote host over ssh: background only the build and redirect everything (`ssh HOST 'cd DIR || exit 1; setsid nohup ./build.sh > build.log 2>&1 < /dev/null &'`), then poll the log; otherwise the ssh call stays open for the whole build.

## Testing on a tablet

Follow [docs/testing.md](docs/testing.md); never improvise on the tablet. In short:

1. Section 0, once: verify `SHA256SUMS`, copy the artifacts to `/var/lib/omarkable/kernel` in full mode, keep `/boot/fitImage.stock` and check its hash against the stock manifest, stage the modules next to the stock ones.
2. Section 1: install `fitImage` atomically, arm the counter at 2 (one attempt), reboot; expect `uname -r` = `6.12.49-omarkable-3.29.1.0`, the counter back at 0 and the boot acknowledged. If the start fails, the counter returns the tablet to the stock OS by itself.
3. Section 4: roll back by copying `fitImage.stock` back (from full mode, or from the stock OS with `root_b` mounted).
4. Before `install-full.sh switch` from the stock side, put the stock `fitImage` back: the switch checks the stock manifest and refuses a changed kernel.
5. Write the outcome into docs/testing.md under a dated "Results" heading, without unit identifiers.

## Where to start

| Task | Start here | Then |
| --- | --- | --- |
| Add a kernel option | `config/omarkable.config` (one line per option, with a reason in the README table) | `./build.sh kernel`; README "What it builds" |
| Change the early boot (`/init`) | `initramfs/omk-cryptinit.c` | `bash initramfs/test-init-host.sh` and `bash initramfs/mutants.sh` on Linux, then `./build.sh kernel`; docs/testing.md section 8 before any tablet |
| Add a driver for the stock kernel (light mode) | `config/stock-modules.config` | `./build.sh stock-modules` with `STOCK_CRCS`; the vmlinux gate must pass; the manifest must say `ready` |
| Change a device tree | `dts/*.dtsi` | `./build.sh kernel && ./build.sh fit`; the build checks the node status it expects |
| Add a patch | `patches/NNNN-subsystem-what.patch` in `git format-patch` form, applied in name order | the build re-extracts the source when a patch changes |
| Move to a new reMarkable release | README, "Moving to a new reMarkable release" | bump the submodule and `source/pin.env` together, rebuild, test |
| Record a build | docs/build-log.md (date, artifacts with sizes and sha256, checks) | none |

## Commits

- One change per commit. Subject `Area: what changed` (for example `stock-abi.sh: works on hosts without dumpimage`), present tense, no period; the body says why, what was built and what was tested on a tablet.
- Stage files by name; never `git add -A`. Before committing, `git status --short` must show nothing under `abi/` or build output.
- Commit the submodule bump, `pin.env` and patch changes for a new release together.

## Related repositories

- **omarkable** (`github.com/peconi/omarkable`): the product. Its `docs/full-mode.md` explains the A/B slots, the boot counter and the full-mode system this kernel boots in; its `AGENTS.md` covers the tablet rules.
- **The website** (omarkable.org): not affected by kernel work.
