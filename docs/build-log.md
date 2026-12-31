# Build log

One entry per build that produced artifacts. Sizes in bytes; sha256 in full for the artifacts a tablet would receive.

## 2026-12-25: first build (reMarkable OS 3.29.1.0)

Host: the shared build VM (Ubuntu 24.04 x86_64, 8 vCPU, 29 GB), `-j4` under `nice -n 19` because the VM owner's Gradle daemon was running. Work dir `~/omarkable-build/kernel-work`, results `~/omarkable-build/kernel-out` on that VM. Repository at `cdd4cab` plus the stock-modules and modcrc changes committed after it (`build-info.txt` says `cdd4cab-dirty`).

Toolchain: `aarch64-linux-gnu-gcc (Ubuntu 13.3.0-6ubuntu2~24.04.2) 13.3.0`, GNU ld 2.42, mkimage 2025.10. Source: `reMarkable/linux-imx-rm@4e2d3d6ff9ca` (`rmpp_6.12.49_v3.29.x`), `linux-imx-rel-6.0-y-3.29.1.0-eadc2c7b4701.tar.gz`, sha256 `0195788788e506fa2b2e7cf32112f6eee14930a8ad4d58be2b9960582c7d62bc` (checked against `source/pin.env` and the submodule's LFS pointer). Patches 0001 and 0002 applied. `SOURCE_DATE_EPOCH` 1793647058.

Times: omarkable kernel (Image, 197 modules, 12 DTBs) 15 min 42 s; the stock-config kernel for the stock-modules step 14 min 27 s, then 24 s for the second stage.

### Artifacts

| File | Size | sha256 |
| --- | --- | --- |
| `fitImage` | 14198240 | `3285fd0d325ba71a9f67f0fc1154c557915cd103ca0ce0302df06540f904d893` |
| `fitImage-gpu` | 14196888 | `1559e61d45e817a29c10b93746123e71d9cc30c9ff544a53c8f8b2519f715f7f` |
| `fitImage-vpu-probe` | 14198348 | `e962d5f330df99796ea3952f86ade4b70b4637d1f7d72580d067cf129dc62380` |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | 3572143 | `04db2bc425177aa834e9b7b78afc38c5782041691acd08928e8d7436082a5507` |
| `stock-modules-6.12.49+git-imx8mm-ferrari-geadc2c7b4701.tar.gz` | 215950 | `2f0d818eddbac90ba3d6d70bdc0822d236bf8295da5c9b2ec9a5a92f56d03866` |
| `config-6.12.49-omarkable-3.29.1.0` | 158865 | `7057d4eca97d7ba075d7bf1abeb9a502b4c87863a578a04404f048b3dc8e0d47` |
| `stock-modules-manifest.tsv` | 3637 | `2eb5bb1356ac2e1d9f952ce8bb2a1a4352ad478cb303d1adf717f9173394d36c` |

The kernel inside every fitImage: `Image` 13983752 bytes, sha256 `d0c16127a2d4843038fffe5d2e5f0bf8052de3d9b7b283db2924665e806f8b8f`, `Linux version 6.12.49-omarkable-3.29.1.0 (omarkable@omarkable-kernel) ... #1 SMP PREEMPT Mon Nov  2 19:17:38 UTC 2026` (the stock Image is 13455368 bytes).

Device trees (`dtbs/`, 52158 to 53147 bytes each): rev E and rev F are identical in every variant, as in reMarkable's own build.

| PCB rev | base (reMarkable's) | gpu | vpu-probe |
| --- | --- | --- | --- |
| C | `8615d6bdb7d3...` | `faec5b8062c7...` | `2db394fe967e...` |
| D | `e7c6f39160f5...` | `c78e6955a9a1...` | `6f6315a2d681...` |
| E, F | `9d1dca977bca...` | `62443eb814a6...` | `99d980bbcede...` |

### Checks that ran

- Every line of `config/omarkable.config` landed as written (1486 options set; `HIDRAW=y`, `USB_HIDDEV=y`, `MODULE_SIG` off, `LOCALVERSION="-omarkable-3.29.1.0"`); kernel release `6.12.49-omarkable-3.29.1.0`. Present in the module set, among others: tun, wireguard, loop, hidp, rfcomm, usb-storage, uas, sd_mod, vfat, exfat, cdc_ether, cdc_ncm, r8152, ax88179_178a, etnaviv, vkms, hantrodec_845s, hx280enc, zram, uinput, and reMarkable's own Wi-Fi (`iw61x_sdw61x`) and Bluetooth (`btnxpuart`) drivers.
- **The base device trees are byte-identical to the four in the tablet's own `/boot/fitImage`** (a copy kept on the build VM only, `STOCK_FIT`): `fitImage` changes the kernel and nothing else.
- Every fitImage carries the four configurations reMarkable's U-Boot asks for, `conf-freescale_ferrari-rev-{c,d,e,f}.dtb`, as the stock fitImage does (`dumpimage -l`). The stock fitImage names its images `fdt-ferrari-rev-<rev>.dtb` and defaults to rev C, ours follow `ferrari.its` (`fdt-freescale_...`, default rev F); U-Boot boots by configuration name, so neither difference matters.
- vpu-probe trees: `/vpu_g1@38300000`, `/vpu_g2@38310000`, `/vpu_h1@38320000` and `/soc@0/blk-ctrl@38330000` are `okay` (they are `disabled` in the base trees): the exact paths U-Boot disables on a QuadLite. gpu trees: `/gpu@38000000` is `vivante,gc` and `okay`.
- mkimage output is deterministic: a second `build.sh fit` produced the same three fitImage hashes.
- **Reproducible:** a second clean build (fresh extraction, another work directory, `W=~/omarkable-build/kernel-work-repro`, 03:56 to 04:14 UTC, without the stock-modules step) gave byte-identical `fitImage`, `fitImage-gpu`, `fitImage-vpu-probe`, modules tarball, config and all 12 DTBs; only `build-info.txt` and the skipped stock-modules files differed.

### The stock-modules set (light mode)

Built against the stock config (`6.12.49+git-imx8mm-ferrari-geadc2c7b4701`) with the CRC table the native-Omarchy spike read from the tablet's booted Image on 2026-12-24 (9411 exports; kept on the build VM only).

The vmlinux gate refused the first two attempts, which is what it is for:

1. With USB storage, FAT/VFAT/exFAT and all USB network drivers: vmlinux gained `sg_pool_*` (SCSI selects `SG_POOL`), `__blockdev_direct_IO` and `dio_*` (FAT and exFAT select `LEGACY_DIRECT_IO`) and `phylib_stubs` plus the MDIO board info (every `PHYLIB` user). Those drivers would import symbols the stock kernel image does not have, so they were removed from `config/stock-modules.config`; they stay in omarkable's own kernel.
2. Without them: `phylib_stubs` again, from `USB_NET_AX88179_178A`, which is on by default under usbnet. Set `is not set`, with `USB_NET_AX8817X`.
3. Passed: vmlinux sha256 `4f21193e69634f49c16db1fa7b81c25209d44135a3da0007c0e6960d8909038b` in both stages.

Result: 19 new modules, all aarch64 with the stock vermagic, 996 imports from the kernel image of which 321 (32 %) had a different CRC in our build and were rewritten to the stock value, 0 unresolved.

| Status | Modules |
| --- | --- |
| ready (8) | `tun`, `loop`, `udp_tunnel`, `ip6_udp_tunnel`, `libcurve25519`, `mii`, `vkms`, `drm_shmem_helper` |
| pending (11) | `wireguard`, `libchacha20poly1305` (need the CRCs of stock `chacha-neon`, `poly1305-neon`, `libcurve25519-generic`); `hidp`, `rfcomm` (stock `bluetooth`); `usbnet`, `cdc_ether`, `cdc_ncm`, `r8153_ecm`, `cdc_subset`, `net1080`, `zaurus` (stock `usbcore`) |

Pending means: every import is known, but some are exported by stock modules whose CRCs come only from a copy of the tablet's `/lib/modules` (`tools/stock-abi.sh`, then `STOCK_MODULES=`). With a stand-in for that directory (the stock-config modules of this build), all 19 came out ready with a load order that loads `usbcore`, `bluetooth`, `chacha_neon`, `poly1305_neon` and `libcurve25519_generic` first: the classification works; the real CRCs need the tablet.

Tool checks: run on the spike's two modules, `tools/modcrc.py` produced files byte-identical to the spike's hand-fitted `vkms.ko` and `drm_shmem_helper.ko`, which loaded on the tablet on 2026-12-24 (10 CRCs rewritten); its export reader returns exactly the 80 CRCs `Module.symvers` lists for `bluetooth.ko`, before and after `strip --strip-debug`.

At the time of this build nothing from it had been loaded or booted on a tablet; what happened since: docs/testing.md, "Results 2026-12-25".

## 2026-12-25: the stock-modules set with the tablet's own module CRCs

Same VM, `-j4` under `nice -n 19` (the VM owner's Gradle daemons were running), repository at `429cffe` (`build-info.txt` says so, not dirty).

The stock ABI was read with `tools/stock-abi.sh omk-full` on the Mac, from omarkable's full mode while it ran the stock kernel: `uname -r` `6.12.49+git-imx8mm-ferrari-geadc2c7b4701`; root_b's `/boot/fitImage` sha256 `ae22c791c4f3...` (the value in full mode's `stock-pin.env` and `stock-manifest.sha256`); `/lib/modules/6.12.49+git-imx8mm-ferrari-geadc2c7b4701` passed `sha256sum -c` against the 168 lines of full mode's stock manifest, so it is reMarkable's directory byte for byte (154 modules, all `.ko.zst`). The Mac has no `dumpimage`, so the script now cuts the kernel out of the FIT with `fdtget` (external data at `data-position` 12288, `data-size` 13455368) and checks it against the FIT's own sha256 node; that Image (`356deec8eaae...`) is byte-identical to `dumpimage -p 0` on the VM, and contains `/proc/version` (a wrong banner is refused: positive control run). `kernel.crc`: 9411 exports, byte-identical to the table the spike read from the booted Image on 2026-12-24.

Build: `STOCK_CRCS=abi/<rel>/kernel.crc STOCK_MODULES=abi/<rel>/modules ./build.sh stock-modules && ./build.sh package` (incremental: 25 s per stage). vmlinux `4f21193e6963...` in both stages, as before. `modcrc: 154 stock modules read, 2480 symbol CRCs, 0 conflicting dropped`; `19 modules: 19 ready, 0 pending, 0 unresolved; 321 kernel CRCs rewritten`.

| File | Size | sha256 |
| --- | --- | --- |
| `stock-modules-6.12.49+git-imx8mm-ferrari-geadc2c7b4701.tar.gz` | 215541 | `684681b6af3f6a1a561819120a0534372a1aa5bf23d08a909468c69d66edb9b8` |
| `stock-modules-manifest.tsv` | 1025 | `f83d9a76ce89c080f7926bce4bf26aa1806dbf6675099f333b07902d8204ff6e` |

Every other line of `SHA256SUMS` (the three fitImages, the modules tarball, config, DTBs) is identical to the first build's. Load order: `stock usbcore`, mii, usbnet, cdc_ether, cdc_ncm, cdc_subset, drm_shmem_helper, `stock bluetooth`, hidp, ip6_udp_tunnel, `stock poly1305_neon`, `stock chacha_neon`, libchacha20poly1305, libcurve25519, loop, net1080, r8153_ecm, rfcomm, tun, udp_tunnel, vkms, `stock libcurve25519_generic`, wireguard, zaurus. The `.ko` files are byte-identical to those of the run just before the `load-order.txt` comment change, which were the ones loaded on the tablet (docs/testing.md, "Results 2026-12-25").

## 2026-12-25: build 2, the read-only fuse map (`NVMEM_SYSFS` plus patch 0003)

Same VM and toolchain, `-j4` under `nice -n 19`, repository `e7377ad`. The new patch changed the source stamp, so everything was rebuilt from a fresh extraction: 04:38:42 to 05:10:08 UTC (omarkable kernel 15 min 28 s, stock stage 1 14 min 39 s, stage 2 41 s), with `STOCK_CRCS` and `STOCK_MODULES` as in the entry above.

| File | Size | sha256 |
| --- | --- | --- |
| `fitImage` | 14198240 | `54db74826adf6a46caf678241dd05cd95914479ac798ff7a734a5dbe87ccf2ba` |
| `fitImage-gpu` | 14196888 | `72cb7d0659dcc3761e07c3ebea629b4963eea5fa1ba0bee1dc4842ddb171ab20` |
| `fitImage-vpu-probe` | 14198348 | `732686bab22f54371b9455a5e3df1d197f42be5a0bcd86f4af350f2c533c16a3` |
| `config-6.12.49-omarkable-3.29.1.0` | 158854 | `f61c5fddd072acf3e8b91a1ed17f153bfac77d15d99bf2a609c83e8258d45ad7` |

The kernel inside: `Image` 13983752 bytes (as in build 1), sha256 `fc08edea0abcc0df3caf83b5a6f08d7a0964b2702191947e843faa625d273695`. Unchanged from the entries above, byte for byte: `modules-6.12.49-omarkable-3.29.1.0.tar.gz` (`04db2bc42517...`; `diff -r` of the unpacked trees is empty), the stock-modules tarball (`684681b6af3f...`) and manifest, all 12 DTBs. In `SHA256SUMS` only `build-info.txt`, the config and the three fitImages differ from build 1.

Checks:

- `CONFIG_NVMEM_SYSFS=y` landed (the fragment check). `System.map` of our build: `imx_ocotp_read` present, `imx_ocotp_write` absent (the patch removes the only reference, so the compiler drops it); the stock-config build's `System.map` has both, as does reMarkable's own kernel (the tablet's `/proc/kallsyms`).
- The patch changes nothing under the stock config: reMarkable's original `drivers/nvmem/imx-ocotp.c`, compiled with the stock-config build's own command line (from `.imx-ocotp.o.cmd`), gives an object whose 14 sections are byte-identical to the patched one's once debug info is stripped, with identical `.text` disassembly; the only difference is the initcall symbol's name, which carries the source line (`__initcall__kmod_nvmem_imx_ocotp__620_645_...` against `..._652_...`). That name and the debug info are why the stock stage-1 `vmlinux` now hashes `4d4af70c75179cae...` instead of `4f21193e6963...`; the gate compares stage 1 with stage 2 of the same source and passed.
- Correction to the first entry: the vpu-probe node paths are not paths that reMarkable's U-Boot disables on a QuadLite. Its board file replaces NXP's `ft_system_setup()` (docs/testing.md, section 2). Afterwards the comment in `dts/omarkable-vpu-probe.dtsi` was rewritten; the four vpu-probe DTBs rebuilt from the new file are byte-identical to build 2's (comments do not reach the DTB).

Booted on the tablet the same night (build 1 too): docs/testing.md, "Results 2026-12-25".

## 2026-12-25: build 3, the memory bus (patches 0004 to 0006, release `v6.12.49-omk2`)

Same VM and toolchain, `-j4` under `nice -n 19` (the VM's throttle pausing the build above a load of 6 never had to), repository `f213534`, with `STOCK_CRCS` and `STOCK_MODULES` as before. The three new patches changed the source stamp, so everything was rebuilt from a fresh extraction: 11:22:33 to 11:53:13 UTC (omarkable kernel 15 min, stock stage 1 14 min 13 s, stage 2 40 s). Before the full build both changed objects were compiled once in the previous tree with `W=1`: no warnings.

| File | Size | sha256 |
| --- | --- | --- |
| `fitImage` | 14198240 | `9633f5967a037d93f787707a9b1fac07e063e7a20ee92a5841e7daa3af3f7760` |
| `fitImage-gpu` | 14196888 | `7e1ef9361e7090960338c80ff911db2234e639cf79f7b2ae4a28b5affce7fc89` |
| `fitImage-vpu-probe` | 14198348 | `2a72abc6b330f6bafcfc4d9ba4f53c271a6501a9dac3ee471d6ca7c2e4ef2298` |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | 3572468 | `d83c17f3801ed401a886b3ab27f1e343fe0e360f64aecc0df6569726a4f54770` |
| `config-6.12.49-omarkable-3.29.1.0` | 158887 | `501d2fc3c1d51e0102016e1fd8cc5de0b40519470a115887d86acc27e44e763e` |
| `build-info.txt` | 1098 | `f0415471ceb829b0da0e597657fb4351210e3984ae203cb9e841d9925755d063` |

The kernel inside: `Image` 13983752 bytes (the same size as builds 1 and 2), sha256 `7771567638810bebc0d8e1de031e9f9a67365d946a1d6e0ebe76b61f994528ed`; 197 modules. Unchanged byte for byte from build 2: every DTB, the stock-modules set (`684681b6af3f...`) and its manifest (`f83d9a76ce89...`). The release's `SHA256SUMS` (the assets only: no DTBs, no vpu-probe image) has sha256 `94f0bf5d47b76c5a5e1a85da7f46ed35b84787b5ec8e4db5ab912cec000bc684`.

Checks:

- `CONFIG_IMX8M_BUSFREQ_OMARKABLE=y` landed (the fragment check). Our `System.map` has `holders_show`, `busfreq_input_event`, `busfreq_input_connect` and `busfreq_input_boost_fn`; the stock-config build's has none of them.
- The patches change nothing in the busfreq driver under the stock config: reMarkable's original `drivers/soc/imx/busfreq-imx8mq.c`, compiled with the stock-config build's own command line, gives `.text`, `.data` and `.rodata` byte-identical to the patched file's, and the same disassembly with relocations. `ci_hdrc_imx.o` under the stock config differs in one place: patch 0006 routes the probe error path's release through `release_bus_freq_dbg()` (which only adds the optional debug message) instead of `release_bus_freq()`; it is a module the stock-modules set never ships (only modules the stock config does not build are kept).
- The stock-config `vmlinux` changed from build 2's `4d4af70c75179cae...` to `0c7f82cbc3dd113b...` (the same in both stock stages, so the stock-modules gate passed): the patched busfreq source moves the lines that `WARN_ON()` records, and `__bug_table` is the only code or data section of the object that differs from the original's (debug info aside).

Booted on the tablet the same morning: docs/testing.md, "Results 2026-12-25: memory bus".

## 2026-12-25: build 4, USB (config lines only, release `v6.12.49-omk3`)

Same VM and toolchain, `JOBS=4` under `nice -n 19` with the VM's throttle (it never had to pause), repository `64c98a1`, with `STOCK_CRCS` and `STOCK_MODULES` as before. Only `config/omarkable.config` changed, so the source stamp stayed and nothing was re-extracted; `build-omarkable` was deleted first, so the omarkable kernel was built from scratch: 15:05:58 to 15:22:39 UTC (omarkable kernel 15 min 35 s, stock stage 1 24 s and stage 2 22 s, both incremental). Before the build the fragment was merged once in a scratch tree to read the resulting `.config`.

| File | Size | sha256 |
| --- | --- | --- |
| `fitImage` | 14200288 | `cf05ea93ddce942cba9231b58a1af0482b4c5842f5265730fb7439b4aa5061a6` |
| `fitImage-gpu` | 14198936 | `4f69a8432132f978aa58c115bb2fd821855443bb6c3b1b8a920335d1dc4e382f` |
| `fitImage-vpu-probe` | 14200396 | `b177a0f144ac02c6d42ab4901df4750a51619e319c79b2d1c80e04635adf22d0` |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | 3810942 | `0ca0316f1487914969cde7b388b8b98aceea6c41ccdcb7c275a8f3f001f56b15` |
| `config-6.12.49-omarkable-3.29.1.0` | 160943 | `0ebcaeff3b30b49a14c52f77a084eb43f75cd21fe2bf1dec1caf3a6b5878c380` |
| `build-info.txt` | 1098 | `5fafe13025e78f313f245bfc680a3f9696b2c03a9dd94b709c7fb3b1079e5b88` |

The kernel inside: `Image` 13985800 bytes (2048 more than builds 1 to 3), sha256 `24c418259f1127d3b36d6863ff59bccec658b20d15f166a17d9e187de5ffcf9a`; 205 modules (197 + 8). Unchanged byte for byte from build 3: every DTB, the stock-modules set (`684681b6af3f...`) and its manifest (`f83d9a76ce89...`); the stock-config `vmlinux` is still `0c7f82cbc3dd113b...` in both stock stages. The release's `SHA256SUMS` (the assets only) has sha256 `0b0aa1263fdf56cd77e25e6e0ba26b773b3d6f28e2d1062898da7a06ca8eb360`.

Checks:

- Every new line landed (the fragment check). `.config` against build 3's: 68 changed lines, all of them the ten new values (`USB_CONFIGFS_MASS_STORAGE=y` and the `USB_F_MASS_STORAGE=y` it selects; `NTFS3_FS`, `USB_NET_RNDIS_HOST`, `USB_IPHETH`, `USB_ACM`, `USB_SERIAL`, `USB_SERIAL_FTDI_SIO`, `USB_SERIAL_CP210X`, `USB_SERIAL_CH341` as modules) and the "is not set" defaults of the menus they open (the other USB serial drivers, three NTFS3 options); no existing option changed.
- The mass-storage function is in the image: `modules.builtin` lists `kernel/drivers/usb/gadget/function/usb_f_mass_storage.ko`, `System.map` has 94 `fsg_`/mass-storage symbols (`fsg_alloc_inst`, `fsg_common_create_lun`, ...); build 3 had the function neither built in nor as a module (its config leaves `USB_F_MASS_STORAGE` unset).
- New modules in the tarball, none removed: `ntfs3`, `rndis_host`, `ipheth`, `cdc-acm`, `usbserial`, `ftdi_sio`, `cp210x`, `ch341`. No compiler warning in the build log.

## 2026-12-25: build 5, the initramfs and the magic-packet wake (draft release `v6.12.49-omk4`)

Same VM and toolchain, `JOBS=4` under `nice -n 19` with the VM's throttle (it paused the build once, 22:02:24 to 22:03:24 UTC, while the VM owner's Gradle build pushed the load to 10.2), repository `2738f5c` on branch `wip/omk4` (`build-info.txt` says so, not dirty): `c5830ee` (the initramfs) plus `wip/wowlan` merged (`patches/0007`, the IW61x magic-packet filter). A first start at `c5830ee` alone (21:32) was stopped after 7 minutes when 0007 joined the release; nothing of it was kept. With `STOCK_CRCS` and `STOCK_MODULES` as before. The new patch changed the source stamp, so everything was rebuilt from a fresh extraction: 21:40:26 to 22:13:20 UTC (omarkable kernel 15 min 46 s, stock stage 1 15 min 50 s with the pause, stage 2 41 s).

| File | Size | sha256 |
| --- | --- | --- |
| `fitImage` | 14527968 | `b2d950ec09cb91abfefaf23b3c98a6088a22b270702ba16bcc8d4d9b0edebb33` |
| `fitImage-gpu` | 14526616 | `72014ed5f829c73ec7279e32640de152841e8255dc6dc82d9e2fda6c3499b175` |
| `fitImage-vpu-probe` | 14528076 | `a36ab42dbb815f901c8948ee4ef6e5c8bf1690afcc7d32b109d2e4a735376c89` |
| `omk-cryptinit` | 597944 | `17d4a028ca0b8300db829eee23b4a62c93898c5bbe7f5abb53ca93d3924508d2` |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | 3811008 | `4bc56312bd0f6352ef56c3aad4656da1d5435a576b438b3d2eed48eacda366f0` |
| `config-6.12.49-omarkable-3.29.1.0` | 161355 | `1b6b692902de44c543008647e0fdcc84a956cf11a043452fda30b3e53297ae48` |
| `build-info.txt` | 1390 | `fdffa829a04e539316bcbb822ed75d727ddb40aebf1b4b0c8e1c37984324667d` |

The kernel inside: `Image` 14313480 bytes (omk3: 13985800, so 327680 more), sha256 `203e2860cdb58925e44290486dff008287b92078f24ee477d7adb291e2639562`; its header's `image_size` (the kernel in memory, BSS included) 14745600 (omk3: 14417920), flags 0xa. The initramfs in it: 258385 bytes of gzip at Image offset 0xb5f3b4 (`__irf_start` to `__irf_end`), a 599040-byte cpio of 8 members, every one with mtime 1793647058. 205 modules. Unchanged byte for byte from build 4 (omk3): every DTB, the stock-modules set (`684681b6af3f...`) and its manifest (`f83d9a76ce89...`). In the modules tarball only `iw61x_sdw61x.ko.zst` (patch 0007) and `modules.builtin*` differ (`zlib_inflate` is built in now, for the initramfs). The release's `SHA256SUMS` (the assets only: `omk-cryptinit` added, no DTBs, no vpu-probe image) has sha256 `5ea6a7c674f3c530f218617263cab22e84dfde4aa97e4e53959c5258e49dd000`.

Checks:

- Every line of `config/omarkable.config` landed (the fragment check). `.config` against build 4's: only `BLK_DEV_INITRD=y`, `INITRAMFS_SOURCE`, `INITRAMFS_ROOT_UID/GID=0`, `RD_GZIP=y` with the six other `RD_*` and `INITRAMFS_COMPRESSION_NONE` "is not set", `INITRAMFS_COMPRESSION_GZIP=y`, and the two options they select, `ZLIB_INFLATE=y` and `DECOMPRESS_GZIP=y`. No existing option changed. No compiler warning in the build log.
- `omk-cryptinit` (`build.sh initramfs`): no `:user:` and no test path among its strings (the gate), the same 597944 bytes when built from two different source paths, and the same file the prototype in omarkable `full/crypt` built (`17d4a028ca0b...`: only comments moved). `tools/initramfs-check.py` read the archive back out of the built `Image`: `/init` byte-identical to it, the members exactly the list's. Red on purpose three times: a binary with one byte changed (`differs`), omk3's Image (`no built-in initramfs`), a list with one mode changed (`archive ..., list ...`).
- The FIT layout against omk3's, `fitImage` and `fitImage-gpu`: `dtc -I dtb` of each FIT with data and hash values masked is identical, `dumpimage -l` differs only in the kernel's size and hash, the four device trees extracted with `dumpimage -p 1..4` are byte-identical, and image 0 is this build's `Image`.
- U-Boot's limits (reMarkable U-Boot 3.29.1.0 source): `loadimage` reads `/boot/fitImage` to 0x50000000 (`include/configs/ferrari.h`, `FITIMAGE_ADDR`); `bootm` copies the uncompressed kernel to the FIT's load address 0x40600000 (`CONFIG_SYS_LOAD_ADDR`), refuses an Image larger than `CONFIG_SYS_BOOTM_LEN` (`boot/image.c`, `image_decomp`; 0x4000000 = 64 MiB, the ARM64 default in `boot/Kconfig`, not set by `ferrari_defconfig`), and refuses a copy that overlaps the FIT (`boot/bootm.c`, `bootm_load_os`: "new format image overwritten"); `booti_setup` (`arch/arm/lib/image.c`) keeps 0x40600000 because the Image header's flags bit 3 is set. omk4: the copy ends at 0x40600000 + 14313480 = 0x413a6908 and the kernel with BSS at 0x40600000 + 0xe10000 = 0x41410000, 0x0ebf0000 = 247398400 bytes (235.9 MiB) below the FIT at 0x50000000 (omk3: 247726080); the FIT itself spans 0x50000000 to 0x50ddad60; the Image is 52795384 bytes (50.3 MiB) under the 64 MiB copy limit. U-Boot copies the device tree to the top of the RAM bank (no `fdt_high` in the environment, so `boot_relocate_fdt` allocates top-down), and the tree's only reserved-memory node is the CMA pool, allocated within 0x80000000 to 0xc0000000: neither near the kernel.
- `initramfs/test-init-host.sh` on this VM: 15 of 15 (docs/testing.md section 8.1). `initramfs/mutants.sh`: 11 of 11 killed after a green baseline; its first run found the test's own timeout ineffective (`unshare --fork` ignores SIGTERM, PID 1 of a namespace takes only SIGKILL) and hung 7 minutes on the unbounded-wait mutant, fixed in `fbd1178`.
- The real `Image` under QEMU 11.2's `imx8mm-evk` machine (the same SoC) on the Mac: docs/testing.md, "Results: omk4 off the tablet".
- **Reproducible:** a second clean build of `2738f5c` (fresh extraction, another work directory, `W=~/omarkable-build/kernel-work-omk4-repro`, 22:15:28 to 22:31:58 UTC, without the stock-modules step) gave byte-identical `fitImage`, `fitImage-gpu`, `fitImage-vpu-probe`, `omk-cryptinit`, modules tarball, config and all 12 DTBs; only `build-info.txt` differed (no stock set line).
- The stock-config `vmlinux` of the stock-modules step is `7e3d9997f62df24c...` in both stages (the gate passed), where build 4 had `0c7f82cbc3dd113b...`. Patch 0007 touches only a module (`CONFIG_NXPIW61X=m`), so this change is not explained yet; the set it produces is byte-identical to build 4's either way.

## 2026-12-27: build 6, Bluetooth recovery (patch 0008, release `v6.12.49-omk5`)

Build 6a from `wip/btpower` dc3811f (failed the device test, docs/testing.md section 9); build 6b, the one below, from 7381f2a. Built on the shared build VM (`./build.sh kernel`, `fit`, `package`; `JOBS=4 NICE=19`, its own `W` and `OUT`; the stock-modules step skipped without `STOCK_CRCS`), 21:46 to 22:07 UTC (6a: 20:49 to 21:05).

| Artifact | sha256 | Bytes |
| --- | --- | --- |
| `fitImage` | `b2d950ec09cb91abfefaf23b3c98a6088a22b270702ba16bcc8d4d9b0edebb33` | 14527968 |
| `fitImage-gpu` | `72014ed5f829c73ec7279e32640de152841e8255dc6dc82d9e2fda6c3499b175` | 14526616 |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | `d9e94648819ffe541c135942239794fc44fea1538009be70e6f532534654eadd` | 3812370 |
| `SHA256SUMS` | `8555f640d256cda5fc951aed0abe78d15a792cb4e32bd399a3752bb7e1df9d60` | |

- `fitImage` and `fitImage-gpu` are byte-identical to omk4's: btnxpuart is a module, so only the modules tarball changed (205 modules; `btnxpuart.ko.zst` carries the new messages "Controller answered at %u baud, not at %u", "Controller answers at neither %u nor %u baud (%d)" and "Command timeout, resetting the controller").
- Before the build, the patched `btnxpuart.c` compiled as an external module against the omk4 build tree with `W=1`: no warnings.
- **Reproducible:** a second clean build of 7381f2a (a fresh clone, fresh extraction, another work directory, `W=~/omarkable-build/kernel-work-omk5-repro`, 22:42 to 22:58 UTC, without the stock-modules step) gave the same `SHA256SUMS` line for line: `fitImage`, `fitImage-gpu`, `fitImage-vpu-probe`, `omk-cryptinit`, the modules tarball, the config and all 12 DTBs, and the same `build-info.txt`.
- Published as `v6.12.49-omk5` (tag at 7381f2a) with omk4's file set: the six artifacts above plus the stock-modules set and its manifest, carried over byte for byte from omk4 (`684681b6af3f...`, `f83d9a76ce89...`; this build skipped that step, and patch 0008 changes only `btnxpuart`, a module the stock kernel builds itself, which the set never ships). The release's `SHA256SUMS` (the assets only) has sha256 `9e1aef97476af3d6f1e02ccd47c2a8241bf9be7874083a946b5ec69266def974`.

## 2026-12-29: build 7, FUSE (`CONFIG_FUSE_FS=m`, release `v6.12.49-omk6`)

Built twice from the same source. The release, the set omarkable's `full/kernel-pin.env` names under the tag `v6.12.49-omk6`, is the first build: f207a3e on the native arm64 build host with GCC 16.1.1 (the maintainer chose the newer compiler). The second build, the same source on omk5's host and toolchain (GCC 13.3, so the diff to omk5 is FUSE alone), also passed on the tablet; it stays documented below as the tested alternative.

### The release: the native arm64 build host (GCC 16.1.1)

From `wip/fuse` f207a3e (one config block: `CONFIG_FUSE_FS=m`; the fragment check confirmed it landed). The first kernel built on the native arm64 build host (Arch Linux ARM, 8 cores) instead of the shared x86 VM: `CROSS_COMPILE=/usr/bin/ ./build.sh` (fetch, initramfs, kernel, fit, package; stock-modules skipped without `STOCK_CRCS`), its own `W` and `OUT`, `JOBS` 8 (the load was under 2) and `NICE` 19, 04:17:27 to 04:28:27 EST (11 min). Host setup for it: `bc`, `uboot-tools` and `dtc` installed with pacman; Arch's gcc package names its compiler `aarch64-linux-gnu-gcc` too but binutils has no `aarch64-linux-gnu-strip`, so the default `CROSS_COMPILE` stopped at the `omk-cryptinit` strip (attempt at 04:16), and `CROSS_COMPILE=/usr/bin/` uses the native tools.

| Artifact | sha256 | Bytes |
| --- | --- | --- |
| `fitImage` | `686ee981c86a807f788243349c94b75f2c6b7646838be2414289a26a275d76c6` | 14001632 |
| `fitImage-gpu` | `fc00947922e8f7e83e8279dc3e956a7b2f9e2e38e8cd9e592581398eb095d090` | 14000280 |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | `4f3ec0f389b0c954f1d9049b69c806581a6766853a096a12b118934f1f5983f6` | 3895350 |
| `omk-cryptinit` | `e3226b7f96efa6e2f008464f0e227b376b450925d6e23dd6e45fa3e282e33c32` | 603552 |
| `config-6.12.49-omarkable-3.29.1.0` | `36c27ea968ff57870d71e5418f2f7152772802cddc1b0247080be592e553b18d` | 161569 |
| `SHA256SUMS` (the build's, with DTBs and `fitImage-vpu-probe`) | `1684834c7d014ff5aee0d9e3cd0537d0a7803c77362c53272251f6a764b75185` | |
| `SHA256SUMS` (release set as for omk5: the six files above, `build-info.txt` `6268d00f4e0e...`, the stock-modules set `684681b6af3f...` and its manifest `f83d9a76ce89...` carried over from omk5; the pinned set) | `63e83dfe9778e9e58be262d45c5654ac87a2ebe8e2e4d974fb9fe6bfcb376867` | |

- **The toolchain changed with the host**, so every built file differs from omk5, not only FUSE: GCC 16.1.1, GNU ld 2.46.0, mkimage 2026.10 and a static glibc 2.43 for `omk-cryptinit` (omk5: Ubuntu's aarch64 cross GCC 13.3.0, binutils 2.42, glibc 2.39). `.config` against omk5's: the four FUSE lines (`FUSE_FS=m`, `CUSE` and `VIRTIO_FS` not set, `FUSE_PASSTHROUGH=y`) plus only compiler-detected lines (`CC_VERSION_TEXT`, `GCC_VERSION=160101`, `AS_VERSION`/`LD_VERSION=24600`, `TOOLS_SUPPORT_RELR=y` with `RELR=y`, `CC_HAS_COUNTED_BY=y`, `CC_HAS_MIN_FUNCTION_ALIGNMENT=y`, `CC_HAS_SANE_FUNCTION_ALIGNMENT=y`, `GCC_PLUGINS` shown as not set). `RELR` packs the kernel's relocations, which is most of the 526336 bytes `fitImage` lost against omk5's 14527968.
- 206 modules (omk5: 205): `kernel/fs/fuse/fuse.ko.zst` is the new one.
- One compiler warning in the build log, GCC 16's `-Wunused-but-set-parameter` in `arch/arm64/mm/hugetlbpage.c` (`huge_pte_clear`, reMarkable's unchanged code).
- `omk-cryptinit` from the unchanged source, now with glibc 2.43: `initramfs/test-init-host.sh` on the build host 15 of 15 (`RESULT pass=15 fail=0`, no loop or dm device left); `initramfs/mutants.sh` was not run (the source did not change).
- **Reproducible:** a second clean build of f207a3e on the same host (a fresh clone, fresh download and extraction, another work directory, `W=~/omarkable-build/kernel-work-omk6-repro`, 04:43:38 to 04:55:03 EST, without the stock-modules step) gave the same `SHA256SUMS` line for line (`fitImage`, `fitImage-gpu`, `fitImage-vpu-probe`, `omk-cryptinit`, the modules tarball, the config and all 12 DTBs) and the same `build-info.txt`.
- Booted on the tablet in full mode with one armed attempt and acknowledged at the first try (docs/testing.md section 10).
- Published as `v6.12.49-omk6`: the tag points at the public commit whose build files are f207a3e's, and the release carries exactly the release set above; omarkable's pin names it (`OMK_KERNEL_SHA256SUMS_SHA256=63e83dfe...`).

### The tested alternative: omk5's toolchain (GCC 13.3), the minimal diff

From main 8628596 (f207a3e's tree plus docs: `config/omarkable.config` with `CONFIG_FUSE_FS=m`), cloned from a git bundle on the x86_64 build VM (Ubuntu 24.04.5, the host and work layout of build 6). Its toolchain packages were unchanged since 2026-12-24 (`dpkg.log`), so they are the ones omk5 used: `gcc-13-aarch64-linux-gnu` 13.3.0-6ubuntu2~24.04.2cross1, `binutils-aarch64-linux-gnu` 2.42-4ubuntu2.12, `libc6-dev-arm64-cross` 2.39-0ubuntu8cross1 (the static glibc of `omk-cryptinit`), `u-boot-tools` 2025.10. `./build.sh kernel`, `fit` and `package` (stock-modules skipped as for omk5) with their own `W` and `OUT`, `JOBS` 4, `NICE` 19, 04:59:40 to 05:15:58 EST (16 min), no compiler warnings.

| Artifact | sha256 | Bytes |
| --- | --- | --- |
| `fitImage` | `b2d950ec09cb91abfefaf23b3c98a6088a22b270702ba16bcc8d4d9b0edebb33` | 14527968 |
| `fitImage-gpu` | `72014ed5f829c73ec7279e32640de152841e8255dc6dc82d9e2fda6c3499b175` | 14526616 |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | `c401b55844f25cd59f8f1c5d925f56bc6525d3a5d2fb003759763b3321247795` | 3892061 |
| `omk-cryptinit` | `17d4a028ca0b8300db829eee23b4a62c93898c5bbe7f5abb53ca93d3924508d2` | 597944 |
| `config-6.12.49-omarkable-3.29.1.0` | `e1a585dddb3b539c1119838be40635aee70bd7b07df121e2bc644d7e6dbaad44` | 161425 |
| `build-info.txt` | `dfa4d1cff1613d05e3fa309d7c98a71727e8d17bfdfb4a8903f84e0b15e59c9c` | 1418 |
| `SHA256SUMS` (the build's, with DTBs and `fitImage-vpu-probe`) | `d4667e33bf7a8ce2ae5058a6ae99c310d4e0ba35193865f1407156d4d0048a54` | |
| `SHA256SUMS` (release set: the six files above, the stock-modules set `684681b6af3f...` and its manifest `f83d9a76ce89...` carried over from omk5; not the pinned set) | `2bd28400b1f1969f8cc10096eb64ae0612a7b393c45097ae7fca5212fb551326` | 744 |

- **The kernel images are omk5's bytes:** `fitImage`, `fitImage-gpu`, `fitImage-vpu-probe`, `omk-cryptinit` and all 12 DTBs have omk5's sha256. `.config` against omk5's: only the four FUSE lines (`FUSE_FS=m`, `CUSE` and `VIRTIO_FS` not set, `FUSE_PASSTHROUGH=y`), no compiler-detected line. The modules tarball adds `kernel/fs/fuse/fuse.ko.zst` (206 modules); the 205 others are byte-identical, the depmod index files regenerated. On the tablet this is omk5's kernel plus a loadable `fuse.ko`.
- Booted on the tablet in full mode (`slot_kernel_tag=v6.12.49-omk6-gcc13`, from a hand-written slot pin), acknowledged at the first try; the full check list of docs/testing.md section 10 passed.
- Not published: the release is the GCC-16 build above. omarkable's pin named this set for a few hours on 2026-12-29 (`OMK_KERNEL_SHA256SUMS_SHA256=2bd28400...`, never released) before it moved to the GCC-16 set.

## 2026-12-29: build 8, Wi-Fi wake filters by name (`patches/0009`, released as `v6.12.49-omk7`)

From `wip/omk7` ec15179 (patch 0009 only; config unchanged) on the native arm64 build host as build 7: `CROSS_COMPILE=/usr/bin/ ./build.sh`, its own `W` and `OUT`, `JOBS` 8, `NICE` 19, GCC 16.1.1, GNU ld 2.46.0, 23:17:31 to 23:28:44 EST (11 min 13 s), no compiler warning. A first build of an earlier form of the patch (one boolean parameter, 7b882f5, 22:58:36 to 23:09:51) was replaced the same evening by the list of names and never used.

| Artifact | sha256 | Bytes |
| --- | --- | --- |
| `fitImage` | `686ee981c86a807f788243349c94b75f2c6b7646838be2414289a26a275d76c6` (omk6's bytes) | 14001632 |
| `fitImage-gpu` | `fc00947922e8f7e83e8279dc3e956a7b2f9e2e38e8cd9e592581398eb095d090` (omk6's bytes) | 14000280 |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | `a53fc4c6acda2608beb5d6871caefe5da6a70d95238e5bd94c7fd28523a9e9bc` | 3896256 |
| `omk-cryptinit` | `e3226b7f96efa6e2f008464f0e227b376b450925d6e23dd6e45fa3e282e33c32` (omk6's) | 603552 |
| `config-6.12.49-omarkable-3.29.1.0` | `36c27ea968ff57870d71e5418f2f7152772802cddc1b0247080be592e553b18d` (omk6's) | 161569 |
| `build-info.txt` | `fe4b4ca50da3f338a43da90c4b14506aa4a5b800e1d0fd09bf8a2dd9aec2275c` | |
| `SHA256SUMS` (the build's, with DTBs and `fitImage-vpu-probe`) | `7ec4535d5d6102dda53f2e2fac282ba1da9f629bf0775b36b478038c9732f147` | |
| `SHA256SUMS` (release set as for omk6: the six files above, the stock-modules set `684681b6af3f...` and its manifest `f83d9a76ce89...` carried over; the pinned set) | `c6ff2b6a9c235ccf680658a1990ada747a912c14c7428cba91bcfb1610d970a7` | |

- The IW61x driver is a module, so the kernel images, the DTBs, `omk-cryptinit` and the config are omk6's bytes; only the modules tarball differs (`iw61x_mlan.ko` and `iw61x_sdw61x.ko`).
- The three changed objects were compile-checked first with build 7's own compiler commands on scratch copies (no file of the shared tree changed).
- Booted on the tablet with one armed attempt (docs/testing.md section 11). Released as `v6.12.49-omk7` on 2026-12-30: this release set, unchanged.

## 2026-12-30: build 9, the charger limit through a sleep (`patches/0010`, draft `v6.12.49-omk8`, superseded by build 10)

From `wip/omk8` 43d705e (patch 0010 only; config unchanged) on the native arm64 build host as build 8: `CROSS_COMPILE=/usr/bin/ ./build.sh`, its own `W` (`kernel-work-omk8`, the source tarball hard-linked from build 8's download) and `OUT`, `JOBS` 8, `NICE` 19, GCC 16.1.1, GNU ld 2.46.0, 03:08:32 to 03:19:51 UTC (11 min 19 s), no compiler warning. `scripts/checkpatch.pl --strict` on the patch: no error, warning or check.

| Artifact | sha256 | Bytes |
| --- | --- | --- |
| `fitImage` | `686ee981c86a807f788243349c94b75f2c6b7646838be2414289a26a275d76c6` (omk6's and omk7's bytes) | 14001632 |
| `fitImage-gpu` | `fc00947922e8f7e83e8279dc3e956a7b2f9e2e38e8cd9e592581398eb095d090` (the same) | 14000280 |
| `modules-6.12.49-omarkable-3.29.1.0.tar.gz` | `f90b6c73f03c62846337f14ab5c12ea2bc1c2cb80c7140b510d873df347c56f4` | 3896676 |
| `omk-cryptinit` | `e3226b7f96efa6e2f008464f0e227b376b450925d6e23dd6e45fa3e282e33c32` (the same) | 603552 |
| `config-6.12.49-omarkable-3.29.1.0` | `36c27ea968ff57870d71e5418f2f7152772802cddc1b0247080be592e553b18d` (the same) | 161569 |
| `build-info.txt` | `70f2435e7e56f14a26cf00ba82c5b1bc92e9edf19467acd5a3475d648c9a54f2` | 1469 |
| `SHA256SUMS` (the build's, with DTBs and `fitImage-vpu-probe`) | `100408f969952fc6b849c2afbef579391879ea17b39ac6f7b399fdbe70202da0` | |
| `SHA256SUMS` (release set as for omk7: the six files above, the stock-modules set `684681b6af3f...` and its manifest `f83d9a76ce89...` carried over) | `5abcf363dd5356018672b4468b3cf4f1a0424d5dbf66835dd6bfc7e130b68ce2` | 744 |

- The FUSB303B driver is a module (`CONFIG_TYPEC_FUSB303B=m`), so the kernel images, all 12 DTBs, `omk-cryptinit` and the config are omk7's bytes; in the modules tarball only `kernel/drivers/usb/typec/fusb303b.ko.zst` differs.
- Reproducible: an earlier build of the same patch code (090d2ed, the commit message then shorter; 02:54:03 to 03:05:22 UTC, its own clean work directory) gave the same modules tarball byte for byte.
- `tests/fusb303b-pm/run.sh` on reMarkable's `fusb303b.c` from the pinned tarball: 9 of 18 cases fail; with the patch: none; 10 mutants of the patch each fail at least one case.
- Not yet on a tablet (docs/testing.md section 12).

## 2026-12-31: build 10, the buck-only mode on a charger (`patches/0011`, released as `v6.12.49-omk8`)

From `wip/omk8` b6a6b64 (patches 0010 and 0011; config unchanged) on the native arm64 build host as build 9: `CROSS_COMPILE=/usr/bin/ ./build.sh`, its own `W` (`kernel-work-omk8c`, the source tarball hard-linked from build 9's download) and `OUT`, `JOBS` 8, `NICE` 19, GCC 16.1.1, GNU ld 2.46.0, 05:12:18 to 05:23:32 UTC (11 min 14 s), no compiler warning. `scripts/checkpatch.pl --strict --no-signoff` on the patch: no error, warning or check.

- Only `kernel/drivers/power/supply/max77963-charger.ko.zst` differs from build 9 (`diff -r` of the two module trees); `fitImage`, `fitImage-gpu`, `fitImage-vpu-probe`, `omk-cryptinit`, the config and all 12 DTBs are build 9's bytes (and so build 8's).
- `modules-6.12.49-omarkable-3.29.1.0.tar.gz` ff00aa509cc5f229b7a92059fbe574580f77b4460c99692473f4a1169dd57a3b (3898076 bytes); `max77963-charger.ko.zst` 79c4ab858739bd6f7d92c0d2cadb4ba5c528bf35d472b67f43e83aa3acdee33c; `fusb303b.ko.zst` 829e49998611611fa8e35eebbb6c6e38dbde108afff2d7128a9cb7c35978d10b (build 9's).
- Reproducible: a build of 7bacc98 (the same driver code, one comment before b6a6b64's change) gave the same modules tarball byte for byte.
- The release set (build 9's nine files with this build's modules tarball and `build-info.txt`; the stock-modules set carried over): `SHA256SUMS` 2fed7befa4a1c33a0c1176d123959118e9b18ec95583cdb5be79da3b79bfcf81.
- Host test: `tests/max77963-behaviour` on reMarkable's file `RESULT checks=44 failures=32`, with the patch `checks=52 failures=0`, 13 of 13 mutants fail it. Device test: docs/testing.md section 13 (not run yet).
- Booted on the owner's tablet on 2026-12-31 with omarkable's pin and one armed attempt: `boot-ok: root_b acknowledged`, `slot_kernel_tag=v6.12.49-omk8`, `slot_kernel_check=ok`, both module hashes as above, `charge_behaviour` lists `inhibit-charge`; the same day on battery a sleep and a magic-packet wake (`hs_wakeup_reason = MAGIC PATTERN`). Released as `v6.12.49-omk8` on 2026-12-31: this release set, unchanged. The charger steps of docs/testing.md sections 12 and 13 are still to run.
