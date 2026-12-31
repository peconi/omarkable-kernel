# omarkable-kernel

The Linux kernel for [omarkable](https://github.com/peconi/omarkable) on the reMarkable Paper Pro (codename `ferrari`), built from reMarkable's own published kernel source. This repository holds only what omarkable adds: a source pin, config fragments, two device-tree variants, seven small patches, the initramfs program and the build scripts. Kernel work lives here so the main project stays free of it and so other projects can use the same kernel.

Not affiliated with or endorsed by reMarkable AS. "reMarkable" and "Paper Pro" are reMarkable AS's trademarks, used here only to say which device this works with.

## What it builds

From one pinned reMarkable release (OS 3.29.1.0, kernel 6.12.49, `source/pin.env`):

| Output | What it is |
| --- | --- |
| `fitImage` | omarkable's kernel with reMarkable's own device trees, built from source. Same layout and configuration names as reMarkable's `ferrari.its`, so reMarkable's U-Boot boots it unchanged. Since omk4 the kernel image carries a small built-in initramfs (below). |
| `omk-cryptinit` | the static program that is the initramfs's `/init` (`initramfs/omk-cryptinit.c`, MIT): it starts a plain slot exactly as the kernel did before and opens an encrypted slot with a key sealed by the tablet's crypto engine (omarkable `docs/encryption-system.md`). Shipped beside the fitImage for omarkable's installer, which uses the same file as a tool (`new-key`, `open`, `remove`). |
| `fitImage-gpu` | the same kernel with device trees that switch the Vivante GPU's 3D core on for etnaviv (OpenGL ES 2.0). Booted in full mode on 2026-12-25 as omarkable's `omarkable-gpu` kernel choice: etnaviv reads `GC600, revision 4653`, Mesa gives OpenGL ES 2.0; for omarkable's panel path it measured slower than the CPU renderer (docs/testing.md section 3). |
| `fitImage-vpu-probe` | the same kernel with device trees that switch the Hantro video engine on. Only for an i.MX 8M Mini Quad: it does not tell a Quad from a QuadLite (reMarkable's U-Boot leaves the nodes on for both); the variant fuse does (`tools/ocotp-variant.sh`, docs/testing.md section 2). The Paper Pro tested on 2026-12-25 is a QuadLite. |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | every module of that kernel, for `/lib/modules/6.12.49-omarkable-3.29.1.0` (next to, never over, the stock kernel's modules). |
| `stock-modules-6.12.49+git-imx8mm-ferrari-geadc2c7b4701.tar.gz` | the extra drivers built for reMarkable's STOCK kernel, with the stock kernel's own symbol CRCs, sorted into `ready/` and `pending/` with a manifest and a load order. This is how light mode, which keeps the stock kernel, can get a VPN. |
| `dtbs/`, `config-*`, `build-info.txt`, `SHA256SUMS` | the device trees on their own, the kernel config, the toolchain and source used, checksums. |

What omarkable's kernel adds to reMarkable's `ferrari_defconfig` (`config/omarkable.config`, each line checked after the merge):

| Area | Options | Why |
| --- | --- | --- |
| VPN | `TUN`, `WIREGUARD` | Tailscale and WireGuard |
| Disk images | `BLK_DEV_LOOP` | the encrypted data image; the stock kernel has no loop device |
| Bluetooth | `BT_HIDP`, `BT_RFCOMM` as modules | the stock config sets both `=y` under `BT=m`, which Kbuild never links |
| USB storage | `SCSI`, `BLK_DEV_SD`, `USB_STORAGE`, `USB_UAS`, `VFAT_FS`, `EXFAT_FS`, `NTFS3_FS`, `NLS_UTF8` | thumb drives, card readers and NTFS disks in host mode |
| USB network | `USB_USBNET`, `USB_NET_CDCETHER`, `USB_NET_CDC_NCM`, `USB_RTL8152`, `USB_NET_AX88179_178A`, `USB_NET_RNDIS_HOST`, `USB_IPHETH` | USB Ethernet adapters; phone tethering (RNDIS for older Android phones, ipheth for iPhones) |
| USB serial | `USB_ACM`, `USB_SERIAL` with `USB_SERIAL_FTDI_SIO`, `USB_SERIAL_CP210X`, `USB_SERIAL_CH341` (modules) | microcontroller boards and serial adapters in host mode |
| USB drive (device side) | `USB_CONFIGFS_MASS_STORAGE` | the tablet as a USB drive for a computer (omarkable Settings > USB > Drive); a bool that selects the mass-storage function into the image, so the stock kernel and the stock-modules set cannot have it |
| FUSE | `FUSE_FS` (module) | file systems in userspace: the desktop's document portal (`xdg-document-portal`, which mounts `/run/user/<uid>/doc` for app file pickers), AppImages, sshfs, rclone; the stock kernel has no FUSE |
| Security keys | `HIDRAW`, `USB_HIDDEV` | FIDO2 and U2F (YubiKey); `HIDRAW` sits in the built-in HID core, so only an own kernel has it |
| Input | `INPUT_UINPUT` | virtual keyboards and tests |
| zram | lz4 next to zstd, idle tracking, recompression | zstd stays the default, as on stock |
| GPU | `DRM_ETNAVIV` (module) | binds only with the gpu device trees |
| Virtual display | `DRM_VKMS` | a KMS device for Hyprland on llvmpipe and capture tests |
| Video engine | `MXC_HANTRO_845`, `MXC_HANTRO_845_H1` (modules) | bind only with the vpu-probe device trees |
| Fuse map, read-only | `NVMEM_SYSFS` plus `patches/0003` | userspace reads the OCOTP fuse words (the Quad or QuadLite variant word, the speed grade); the patch registers the OCOTP read-only and without a write operation, so nothing in Linux can program a fuse |
| Initramfs | `BLK_DEV_INITRD`, `INITRAMFS_SOURCE` (one static `/init`, built by `build.sh`), gzip only | the early unlock of an encrypted system slot; a plain slot is mounted read-only and started exactly as without it, and every failure in `/init` reboots into the boot counter's fallback (docs/testing.md section 8) |
| Memory bus scaling | `IMX8M_BUSFREQ_OMARKABLE` plus `patches/0004` to `0006` | the DDR bus drops from 3000 to 100 MT/s only while no driver holds a high request: `/sys/devices/platform/busfreq/holders` shows who holds it, the enable switch takes the driver's lock, any key, tap, pen or pointer input raises the bus for about a second (`busfreq_imx8mq.input_boost`), and the USB glue can stop holding it while a cable is in (`ci_hdrc_imx.busfreq_high`, on by default as stock); docs/testing.md section 6 |
| Wake on a magic packet | `patches/0007` | reMarkable's IW61x Wi-Fi driver offers cfg80211's magic packet trigger but never programs a firmware filter for it; the patch adds one (the MAC 16 times, as upstream mwifiex), so omarkable's Wake from the network wakes a sleeping tablet on a magic packet (and on any TCP frame, such as an SSH attempt, only while reMarkable's own TCP filter is on: `patches/0009`); nothing changes until userspace sets the trigger; docs/testing.md section 7 |
| Wake on LAN without stray wakes | `patches/0009` | reMarkable's driver appends its own filter "any IPv4 or IPv6 TCP frame wakes the host" to every firmware filter table, so a server closing an idle connection woke a sleeping tablet every few minutes. The patch makes the wake filters a list of names in `/sys/module/iw61x_mlan/parameters/omk_wake_filters` (writable at runtime, read at every suspend; default `magic`, the magic packet of 0007; `tcp-any` adds reMarkable's filter back; unknown names are ignored with a log line, so filters can be added later); omarkable's Settings picks Magic packet or Any network traffic; docs/testing.md section 11 |
| Charging through a sleep | `patches/0010` | reMarkable's FUSB303B driver lowered the charger's input limit to its safe current (50 mA) when the USB controller took the gadget off the bus for a system suspend, and the port read that restores it never ran before the sleep, so a tablet asleep on a charger charged at about 10 mA. The patch ignores the USB controller's notices from the PM prepare to the complete step (a 500 mA limit from a computer port still follows the gadget down, as USB 2.0 asks), finishes a negotiation in flight before the sleep, and reads the port once after it; cable changes still go through the interrupt; `tests/fusb303b-pm` (host); docs/testing.md section 12 |
| Buck only on a charger | `patches/0011` | reMarkable's MAX77963 driver could switch the charger on (Charger) or the whole input path off (Off, the battery runs the tablet), but not the IC's MODE 0x4: the input runs the tablet and the battery is neither charged nor drained. The patch adds the standard power_supply `charge_behaviour` to `max77963-charger` (`auto` = Charger, `inhibit-charge` = MODE 0x4, `force-discharge` = Off), refuses a change while the IC supplies an OTG accessory, and serialises it with `charger_mode`; a charge limit can then hold the battery on the charger without discharging it; `tests/max77963-behaviour` (host); docs/testing.md section 13 |
| Bluetooth that stopped answering | `patches/0008` | reMarkable's copy of btnxpuart returns the controller to 115200 baud at every power off and reruns its setup at every power on; when the controller does not answer that last command it stays at 3000000 baud and every later power on fails until a restart (a driver reload does not help). The patch makes setup ask the controller at 115200 and then at 3000000 and keep the speed that answers, and wires the driver's independent reset on a command timeout to this kernel's `hdev->cmd_timeout` (the driver set only `hdev->reset`, which 6.12 never calls), at most once per 30 s; docs/testing.md section 9 |
| Reproducibility | `MODULE_SIG` off, fixed `LOCALVERSION` | the stock build signs nothing it ships and does not enforce signatures, but generates a random key at build time |

Everything else stays exactly as reMarkable configured it.

## How omarkable uses it

- **Full mode** (omarkable on the tablet's second root slot) boots this repository's `fitImage` by default, with `modules-*.tar.gz` unpacked into the slot; omarkable's installer downloads both from the release its `full/kernel-pin.env` names, and `--kernel stock` keeps reMarkable's own `fitImage` instead (omarkable `docs/full-mode.md` section 14). First booted on 2026-12-25, with the session, Wi-Fi, input, our drivers and the boot acknowledgement all working (docs/testing.md, "Results 2026-12-25"). The stock slot keeps reMarkable's kernel untouched, and the boot counter falls back to it when a new kernel does not come up (docs/testing.md).
- **Light mode** (omarkable next to the stock OS) keeps reMarkable's kernel. The stock-modules set (`config/stock-modules.config`) gives it the drivers that can be added to that kernel as plain modules: TUN and WireGuard, loop devices, Bluetooth HIDP and RFCOMM, CDC ECM and NCM USB network adapters (RTL8153 adapters through `r8153_ecm`), and vkms. USB storage, FAT and exFAT, the r8152 and AX88179 drivers, hidraw, the GPU and the video engine need code inside the kernel image itself (the build's vmlinux gate refused each of them), so they exist only in omarkable's own kernel. Only modules marked `ready` in the manifest are candidates; with the tablet's own module CRCs all 19 are ready, and 17 of them (all but vkms and drm_shmem_helper, whose byte-identical spike copies loaded on 2026-12-24) were loaded and unloaded on the stock kernel on 2026-12-25 without one CRC refusal (docs/testing.md, "Results 2026-12-25").

## Where the kernel source comes from

reMarkable publishes each release's kernel as one source tarball in [github.com/reMarkable/linux-imx-rm](https://github.com/reMarkable/linux-imx-rm), stored with Git LFS: the repository itself is a few kilobytes, with no kernel history in it. So the dependency is both:

- a **git submodule**, `source/linux-imx-rm`, pinned to commit `4e2d3d6ff9ca` of branch `rmpp_6.12.49_v3.29.x` ("reMarkable Paper Pro / Pure 3.29.1.0"). Cloning it costs 16 KB; its LFS pointer file carries the tarball's sha256 and size.
- **`fetch.sh`**, which downloads that tarball from GitHub's LFS endpoint for the pinned commit (no git-lfs needed; with git-lfs installed the submodule already holds the real file and fetch.sh uses it) and accepts it only if its size and sha256 match both `source/pin.env` and the submodule's pointer.

There is no kernel git history to pin instead: reMarkable publishes only these release snapshots.

## Building

On a Linux host (x86_64 or arm64; Ubuntu 24.04 tested) with:

```sh
sudo apt install gcc-aarch64-linux-gnu libc6-dev-arm64-cross make bc bison flex libssl-dev libelf-dev kmod \
  u-boot-tools device-tree-compiler python3 zstd curl
git clone --recurse-submodules https://github.com/peconi/omarkable-kernel
cd omarkable-kernel
./build.sh            # fetch, kernel, fitImages, stock modules, package
```

Work files go to `~/omarkable-build/kernel-work`, results to `~/omarkable-build/kernel-out` (`W=` and `OUT=` change both). On 4 cores of an x86_64 VM the kernel takes about 16 minutes and the stock-modules step about 15 more (docs/build-log.md). `./build.sh initramfs`, `kernel`, `fit`, `stock-modules` and `package` run single steps (the kernel step builds the initramfs first and checks that the built `Image` carries exactly that archive). The build uses every CPU when the machine is idle and `-j4` under `nice -n 19` otherwise (`JOBS=`, `NICE=`).

The stock-modules step needs the stock kernel's symbol CRCs, which come from the user's own tablet and never from this repository:

```sh
tools/stock-abi.sh root@10.11.99.1            # read-only: /proc/kallsyms, /boot/fitImage, /lib/modules
STOCK_CRCS=abi/6.12.49+git-imx8mm-ferrari-geadc2c7b4701/kernel.crc \
STOCK_MODULES=abi/6.12.49+git-imx8mm-ferrari-geadc2c7b4701/modules ./build.sh
```

Without `STOCK_CRCS` that step is skipped. Without `STOCK_MODULES`, modules that import symbols from stock modules (the USB core, Bluetooth) stay `pending`. Safety gates in that step: the stock config is built first, then the extra drivers on top, and the set is refused unless the kernel image (`vmlinux`) is byte-identical in both builds, so no line of `config/stock-modules.config` can change built-in code; only modules the stock config does not build are kept, never replacements of stock modules.

**Reproducible:** every timestamp comes from `SOURCE_DATE_EPOCH` (the pinned commit's date), the build user, host and number are fixed, nothing is signed with a random key, and the tarballs are written with sorted names and fixed owners and times. The same toolchain gives the same bytes; `build-info.txt` records the toolchain.

## Layout

| Path | Content |
| --- | --- |
| `source/pin.env` | the pinned release: commit, tarball, sha256, size, the stock and our kernel release strings |
| `source/linux-imx-rm` | the submodule (reMarkable's repository at the pinned commit) |
| `fetch.sh`, `build.sh` | download and verify; build |
| `config/omarkable.config` | omarkable's kernel options on top of `ferrari_defconfig` |
| `config/stock-modules.config` | the drivers built for the stock kernel |
| `dts/omarkable-gpu.dtsi`, `dts/omarkable-vpu-probe.dtsi` | the two device-tree variants, each compiled on top of every PCB revision's board file |
| `patches/` | numbered patches applied to reMarkable's source in order |
| `initramfs/` | `omk-cryptinit.c` (the initramfs's `/init` and the installer's tool), its host test (`/init` as PID 1 in a namespace) and the mutants that prove the test can fail |
| `tools/make-its.sh` | the FIT layout U-Boot expects |
| `tools/initramfs-check.py` | reads the initramfs out of the built `Image` and checks it against the build's files |
| `tools/kcrc.py`, `tools/modcrc.py`, `tools/stock-abi.sh` | the stock kernel's CRCs, fitting modules to them, reading them from a tablet |
| `tools/ocotp-variant.sh` | on the tablet, with this kernel: reads the variant fuse word (read-only) and decodes Quad or QuadLite as U-Boot does |
| `docs/testing.md` | how to try a kernel safely in full mode, Quad or QuadLite, rolling back, and the results |
| `docs/build-log.md` | builds made so far, with sizes and checksums |

## Moving to a new reMarkable release

1. `git -C source/linux-imx-rm fetch origin <new branch>` and check out its newest commit; read the new tarball name, sha256 and size from its LFS pointer file.
2. Update every value in `source/pin.env` (release strings from the new `ferrari_defconfig` and the tablet's `uname -r`).
3. `./build.sh`; a patch that no longer applies or a config line that no longer lands stops the build with the reason.
4. Commit the submodule bump, `pin.env` and any patch changes together, then test as in docs/testing.md.

## Contributing

Pull requests and bug reports are welcome. Start with [CONTRIBUTING.md](CONTRIBUTING.md): the build, the checks, testing on a tablet and the license terms. omarkable's [contributing guide](https://github.com/peconi/omarkable/blob/main/CONTRIBUTING.md) covers the rest.

## License

GPL-2.0-only for everything that becomes part of the kernel (patches, config fragments, device-tree files); MIT for the scripts and for `initramfs/omk-cryptinit.c`, a userspace program that the image carries as its initramfs. `omk-cryptinit` is linked statically against the toolchain's glibc (LGPL-2.1-or-later; `build-info.txt` names the version), so anyone can relink it with another glibc from this repository's source. Details and the source obligations of anyone distributing built kernels: `LICENSE`. This repository never contains reMarkable's binaries.
