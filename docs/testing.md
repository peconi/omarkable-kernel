# Testing a kernel safely in omarkable's full mode

How to boot a kernel from this repository on a reMarkable Paper Pro without risking the tablet, how to read the VPU probe, and how to go back. Nothing here writes a fuse, the eMMC boot partitions or the stock slot. Everything runs over SSH from a computer on the USB cable (`ssh omk-full` = full mode, `ssh omk-tablet` = the stock OS; omarkable `docs/full-mode.md` explains both).

Status: written 2026-12-25; the results of the first tests are in "Results 2026-12-25" at the end. Section 8.2 (`v6.12.49-omk4` on the plain slot, and its magic-packet wake) passed on the tablet on 2026-12-26 ("Results 2026-12-26: omk4 on the tablet"); section 8.3 (the CAAM seal) has not run yet. Section 10 (`v6.12.49-omk6`, FUSE) passed on 2026-12-29.

## How the safety net works

- **Two slots.** The stock reMarkable OS stays on `root_a` with its own kernel; full mode runs from `root_b`, whose `/boot/fitImage` is the only file a kernel test changes. U-Boot always loads `/boot/fitImage` from the selected slot, so the stock slot cannot be affected by anything below.
- **The boot counter.** Before each start the SPL raises the selected slot's counter (`/sys/devices/platform/lpgpr/rootb_errcnt`); once a counter is already 3, it starts the other slot instead. Full mode's `omarkable-boot-ok` resets the counter only after a start is really usable (USB network up, sshd listening, the panel drawing). A counter armed at 2 therefore gives a new kernel exactly one attempt: if that start never gets acknowledged, the next start is the reMarkable OS. `swu_applied=1` (full mode keeps it set) makes that fallback clean instead of leaving the stock OS in rescue mode.
- **Every failure ends in a reboot.** Kernel panic: `panic=2` on U-Boot's command line. Hang after systemd starts: the hardware watchdog (`RuntimeWatchdogSec=1min`). Start that never becomes usable: `omarkable-boot-deadline.timer` (10 minutes). Emergency mode: reboots after 15 s. A hang before systemd starts has no watchdog: hold the power button about 10 s to force the tablet off, then press it once; that start goes to the reMarkable OS because the counter is at 3.
- **Last resort**, if neither slot starts: reMarkable's USB recovery (omarkable `docs/full-mode.md` section 5). Never without the owner.

## 0. Before the first test (once)

```sh
# On the build host: the artifacts and their checksums
cd ~/omarkable-build/kernel-out && sha256sum -c SHA256SUMS
ssh omk-full mkdir -p /var/lib/omarkable/kernel
scp fitImage fitImage-gpu fitImage-vpu-probe modules-6.12.49-omarkable-3.29.1.0.tar.gz SHA256SUMS omk-full:/var/lib/omarkable/kernel/
```

In full mode (`ssh omk-full`, root):

```sh
cd /var/lib/omarkable/kernel && sha256sum -c --ignore-missing SHA256SUMS
cat /proc/cmdline | grep -o 'root=[^ ]*'                     # root=/dev/mmcblk0p3: running from root_b
cat /sys/devices/platform/lpgpr/{root_part,rootb_errcnt,swu_applied,boot_flow}   # b 0 1 regular
# Keep the stock kernel next to ours, once, and prove it is the stock one:
[ -f /boot/fitImage.stock ] || cp -p /boot/fitImage /boot/fitImage.stock
grep '  boot/fitImage$' /usr/lib/omarkable/full/stock-manifest.sha256 | cut -d' ' -f1
sha256sum /boot/fitImage.stock                                # the same hash as the line above
# Our modules go next to the stock ones (the stock directory is not touched). Never extract the
# tarball with -C /: full mode's /lib is a symlink to usr/lib, and GNU tar replaces a symlink with
# the directory it is about to extract (checked with GNU tar 1.35: lib -> usr/lib became a real
# directory and / took the tarball's mode), which would leave the root without its dynamic loader.
mkdir -p stage && tar -xzf modules-6.12.49-omarkable-3.29.1.0.tar.gz -C stage
mv stage/lib/modules/6.12.49-omarkable-3.29.1.0 /usr/lib/modules/ && rm -rf stage
ls -ld /lib /lib/modules/*                                    # /lib -> usr/lib, both releases
```

`boot_flow` must read `regular`: a `falcon` start would reuse the device tree U-Boot stored at the previous start. While `/boot/fitImage` differs from the stock one, `stock-manifest.sha256` reports it as changed; `install-full.sh switch` from the stock side checks that manifest, so restore the stock `fitImage` (section 4) before switching back into full mode from the reMarkable side.

## 1. Boot omarkable's kernel once (base device trees)

Change one thing at a time: first our kernel with reMarkable's own device trees.

```sh
cp /var/lib/omarkable/kernel/fitImage /boot/fitImage.new && sync
mv /boot/fitImage.new /boot/fitImage && sync
echo 2 > /sys/devices/platform/lpgpr/rootb_errcnt              # one attempt, then the reMarkable OS
cat /sys/devices/platform/lpgpr/{rootb_errcnt,swu_applied}     # 2 1
omarkable-reboot --yes
```

Then, from the computer (allow about a minute):

```sh
ssh omk-full 'uname -r; systemctl is-system-running; cat /sys/devices/platform/lpgpr/rootb_errcnt; journalctl -b -u omarkable-boot-ok | tail -2'
# want: 6.12.49-omarkable-3.29.1.0, running, 0, "boot-ok: root_b acknowledged"
ssh omk-full 'ip -4 addr show wlan0; lsmod | grep -E "iw61x|btnxpuart"; dmesg --level=err,warn | tail -20'
```

If `ssh omk-full` does not answer within 12 minutes but `ssh omk-tablet` does, the kernel did not come up and the tablet fell back to the reMarkable OS: restore as in section 4 (from the stock side). If root_b keeps a persistent journal (`/var/log/journal` exists there), the failed start's kernel log is in it; read it from the stock side before restoring.

## 2. Quad or QuadLite

Question: is the tablet's i.MX 8M Mini a Quad (`MIMX8MM6`, with the Hantro video engine) or a QuadLite (`MIMX8MM5`, the same chip with the video engine fused off)? Never write or blow a fuse to find out: fuses are one-time programmable, and a wrong write can leave the board unbootable.

**What does not answer it: the device-tree probe this section first described.** It assumed that reMarkable's U-Boot runs NXP's `ft_system_setup()`, whose `disable_vpu_nodes()` marks the video-engine nodes `disabled` on a Lite part, so that booting `fitImage-vpu-probe` and reading `/proc/device-tree/*/status` would answer without touching the engine. It does not run: reMarkable's board file replaces that weak function with its own (`board/reMarkable/ferrari/ferrari.c` line 139 of u-boot 3.29.1.0 `caca3f2591c5`: `ft_system_setup()` returns `ft_add_optee_node()`, "as only optee related FDT patching is useful for us"). The shipped binaries agree: in both boot partitions (`mmcblk0boot0`, U-Boot `caca3f2591c5`; `mmcblk0boot1`, U-Boot `a8ec0b6d5d53`, which starts slot b) `grep -c -a -F` finds 0 copies of `disable_fdt_nodes()`'s message `Modify %s:%s disabled` and of the path `/vpu_g1@38300000` (reads only). So the four nodes would read `okay` on a QuadLite too, the block-control driver would bind to a block that may be fused off, and loading the Hantro drivers would power it up. The answer has to come from the fuse itself.

### 2.1 Read the variant fuse (read-only)

omarkable's kernel has `CONFIG_NVMEM_SYSFS` with `patches/0003`: the OCOTP fuse map appears as `/sys/bus/nvmem/devices/imx-ocotp0/nvmem`, registered read-only and without a write operation. `imx_ocotp_write` is not even part of the kernel (absent from `/proc/kallsyms`; reMarkable's kernel has it), so reading cannot program anything. U-Boot decides from OCOTP `TESTER4` (`get_cpu_variant_type()` in `arch/arm/mach-imx/imx8m/soc.c`): bits 1:0 give the cores (0 or 1 Quad, 2 Dual, 3 Solo) and any of bits 20:18 set means Lite. The nvmem file maps OCOTP register `0x400 + 0x10 * n` to byte offset `4 * n`, so `TESTER4` (0x450) is at byte 0x14; the kernel's own speed-grade cell is at byte 0x10 for register 0x440 (`imx8mm.dtsi`, `speed-grade@10 /* 0x440 */`), the same mapping.

```sh
scp tools/ocotp-variant.sh omk-full:/var/lib/omarkable/kernel/
ssh omk-full bash /var/lib/omarkable/kernel/ocotp-variant.sh
```

The script reads with `od` only. Before decoding it checks the offset mapping against `/sys/devices/soc0/serial_number` (the unique ID in bytes 0x4 to 0xb; compared, never printed). A second check by hand: `TESTER3` at byte 0x10 decodes to the speed grade and market segment the kernel logs at boot (`imx-cpufreq-dt: cpu speed grade 3 mkt segment 0`: bits 9:8 and 7:6).

### 2.2 Confirm on the engine: only on a Quad

Only when 2.1 reads a Quad without the Lite bits. On a QuadLite stop after 2.1: nothing needs to touch the video engine (the tablet tested on 2026-12-25 is a QuadLite, so this was not run).

```sh
# In full mode on omarkable's base kernel:
printf 'blacklist hantrodec_845s\nblacklist hx280enc\n' > /etc/modprobe.d/omk-vpu-probe.conf
cp /var/lib/omarkable/kernel/fitImage-vpu-probe /boot/fitImage.new && sync
mv /boot/fitImage.new /boot/fitImage && sync
echo 2 > /sys/devices/platform/lpgpr/rootb_errcnt
omarkable-reboot --yes
# then: the probe trees booted (all four nodes read okay on every unit; this proves nothing about the variant)
ssh omk-full 'tr -d "\0" < /proc/device-tree/omarkable,variant; echo'           # vpu-probe
ssh omk-full 'modprobe hantrodec_845s; dmesg | grep -i hantrodec | tail -5'
# Quad: "hantrodec: Core 0 HW ID=0x6731...." (G1) and "Core 1 HW ID=0x6732...." (G2), then "module inserted"
ssh omk-full 'modprobe hx280enc; dmesg | grep -i hx280enc | tail -3'
# Quad: "hx280enc: HW at base <0x38320000> with ID <0x........>" (product fields 0x6280, 0x7280, 0x8270, 0x8290, 0x4831)
ssh omk-full 'rmmod hx280enc hantrodec_845s'
# back to the base kernel:
ssh omk-full 'cp /var/lib/omarkable/kernel/fitImage /boot/fitImage.new && sync && mv /boot/fitImage.new /boot/fitImage && sync && rm /etc/modprobe.d/omk-vpu-probe.conf && omarkable-reboot --yes'
```

The ID lines come from `patches/0001` and `0002` (the stock drivers read the ID register but log it only at debug level). The blacklist stops automatic loading only; `modprobe` by name still loads. If the tablet stops answering during `modprobe`, the hardware watchdog (armed by systemd) resets it within about a minute; that start was already acknowledged, so it comes back in full mode.

Record the result in omarkable's `docs/hardware.md`, row "Quad or QuadLite".

## 3. The GPU variant

With omarkable's full mode on its kernel choice (omarkable `docs/full-mode.md` section 14) the GPU kernel is a recorded choice, not a hand copy: put `fitImage-gpu` of the release into `/var/lib/omarkable/kernel/<tag>/`, then `omarkable-kernel set omarkable-gpu` (the plan: the counter armed at 2 first) and `--execute --plan-id ID --confirm "KERNEL root_b"`. Read: `tr -d "\0" < /proc/device-tree/omarkable,variant` (`gpu`), `ls /dev/dri` (a new `renderD128`), `dmesg | grep -i etnaviv` (want `model: GC600, revision: 4653`). Back: `omarkable-kernel set omarkable` the same way. A start that does not come up falls back as in section 1.

Result 2026-12-25 (release `v6.12.49-omk1`, `fitImage-gpu` `72cb7d0659dc...`): the start was acknowledged 24 s after the restart, and

```
omarkable,variant: gpu
[    3.248168] etnaviv etnaviv: bound 38000000.gpu (ops gpu_ops [etnaviv])
[    3.248431] etnaviv-gpu 38000000.gpu: model: GC600, revision: 4653
[    3.250251] [drm] Initialized etnaviv 1.4.0 for etnaviv on minor 1
/dev/dri: card0 (the display controller), card1, renderD128 (crw-rw-rw- root render)
eglinfo -B: OpenGL ES profile renderer: Vivante GC600 rev 4653
            OpenGL ES profile version: OpenGL ES 2.0 Mesa 26.3.3-arch1.1
/sys/devices/platform/38000000.gpu/power/runtime_status: suspended (whenever nothing renders)
```

The device-tree recipe is therefore VERIFIED on this tablet (3D core only; the GPU PLL at 800 MHz; the thermal map's cooling device `38000000.gpu` registers). One deep suspend with the GPU in use (sway on GLES2) woke on the RTC with no etnaviv message and rendering as before. For omarkable the GPU path measured slower than the CPU renderer on every count (omarkable `docs/hardware.md` section 2.3: screencopy frames are read back from GPU memory for the panel bridge), so omarkable keeps it as an off-by-default Settings row and the tablet was left on `fitImage`. The 2D core (GC520 at 0x38008000) stays out of `dts/omarkable-gpu.dtsi`: nothing in Mesa or wlroots uses it, so no release with it was built.

## 4. Rolling back

From full mode (the new kernel boots, but something is wrong):

```sh
cp /boot/fitImage.stock /boot/fitImage.new && sync && mv /boot/fitImage.new /boot/fitImage && sync
omarkable-reboot --yes
```

From the reMarkable OS (the new kernel did not come up and the counter brought the tablet back to stock), as root on `ssh omk-tablet`:

```sh
cat /proc/cmdline | grep -o 'root=[^ ]*'                     # root=/dev/mmcblk0p2: running stock, root_b is free
mkdir -p /tmp/omk-b && mount /dev/mmcblk0p3 /tmp/omk-b
cp /tmp/omk-b/boot/fitImage.stock /tmp/omk-b/boot/fitImage.new && sync
mv /tmp/omk-b/boot/fitImage.new /tmp/omk-b/boot/fitImage && sync
grep '  boot/fitImage$' /tmp/omk-b/usr/lib/omarkable/full/stock-manifest.sha256 | cut -d' ' -f1; sha256sum /tmp/omk-b/boot/fitImage
umount /tmp/omk-b
# then back into full mode the usual way: install-full.sh switch (plan, then --execute with its plan id)
```

The modules directory of our kernel can stay in root_b; the stock kernel never reads it. Remove it with `rm -rf /lib/modules/6.12.49-omarkable-3.29.1.0` in full mode when the kernel is no longer wanted.

## 5. The stock-modules set (light mode), when the tablet is free

Not loaded anywhere yet. The build checked offline, for every module: the stock kernel's vermagic, an aarch64 ELF, every import resolved against the stock kernel's own export table (CRCs rewritten to the stock values), dependencies present, and the stock kernel image unchanged by the extra drivers (`build.sh`, `tools/modcrc.py`). Only modules in `ready/` qualify; `pending/` ones import symbols from stock modules whose CRCs need `STOCK_MODULES` (tools/stock-abi.sh).

First load, on the stock OS, one module at a time, from a scratch directory, never `/lib/modules`:

```sh
mkdir -p /home/root/omarkable/kmod-test && cd /home/root/omarkable/kmod-test   # copy ready/*.ko and load-order.txt here
cat load-order.txt                      # "stock NAME" lines: modprobe that stock module first
insmod ./tun.ko && dmesg | tail -3 && ls -l /dev/net/tun
rmmod tun
```

An unsigned module taints the stock kernel (taint flag E, as with any out-of-tree module); `rmmod` and a reboot clear everything. A refused CRC shows as `disagrees about version of symbol` in `dmesg`: report the symbol and do not force-load.

## 6. The memory bus (busfreq)

The DDR bus has two working points in reMarkable's busfreq driver: High (3000 MT/s, DRAM rail 0.95 V) and Low (100 MT/s with the DRAM PLL bypassed, rail 0.80 V; "Audio" uses the same point). It drops to Low one second after the last high request is released, and only then. Since `patches/0004` (with `CONFIG_IMX8M_BUSFREQ_OMARKABLE`) the driver says who holds it:

```sh
cat /sys/devices/platform/busfreq/time_in_mode      # High/Audio/Low, in 1/100 s since boot
cat /sys/devices/platform/busfreq/holders           # mode, the three totals, one "holder DEVICE MODE N" line per request
cat /sys/class/regulator/regulator.*/name | grep -n BUCK3   # the DRAM rail: 950000 uV High, 800000 uV Low
```

Who can hold it in this tree (`grep -rn request_bus_freq`): the USB glue (`32e40000.usb`, from probe or the last exit from low-power mode until the next entry, so the whole time a cable to a computer or a charger is in), the eMMC host while active (runtime PM, about 50 ms after the last command), LCDIF and the DSI bridge while the panel updates (runtime PM), and for a moment each: the CAAM RNG per read, OP-TEE per call, the OCOTP per read, the UART at open (it falls back to PIO at once: `CONFIG_DMADEVICES` is off, so the release follows the request), the touch controller on pen contact and on runtime resume, the e-paper PMIC on `vpdd_length`, and since `patches/0005` any input event (`busfreq_imx8mq.input_boost`, counted in `busfreq/input_boosts`). The Wi-Fi SDIO host carries `fsl,no-bus-freq` in reMarkable's device tree and never holds it.

So with a USB cable in, the bus stays High whatever the rest of the system does; that is what every measurement over the cable saw before 2026-12-25. To see the idle state of a tablet on battery without unplugging, switch the USB data role off and reach the tablet over Wi-Fi (`ssh -o HostName=<the tablet's Wi-Fi address> omk-full`), or run a detached script that switches it back:

```sh
echo none > /sys/class/usb_role/ci_hdrc.0-role-switch/role     # USB data off (charging continues); the bus is Low within seconds
echo device > /sys/class/usb_role/ci_hdrc.0-role-switch/role   # back
echo 0 > /sys/devices/platform/busfreq/enable                  # force High (scaling off), for comparisons; 1 = scaling on
```

`patches/0006` adds `ci_hdrc_imx.busfreq_high` (default `Y`, as stock). With `N` an attached controller no longer holds the bus; it takes effect at the next exit from low-power mode, so write it and then cycle the role (`none`, then `device`), or set it at boot with `options ci_hdrc_imx busfreq_high=0` in `/etc/modprobe.d`. The measuring scripts (latency, power per profile, the checks after a kernel change) are omarkable's `tools/bench/busfreq/`.

## 7. Wake on a magic packet (`patches/0007`)

What the source says (reMarkable's 3.29.1.0 tree): without a WoWLAN trigger cfg80211 disconnects the Wi-Fi interface at every suspend (`net/wireless/sysfs.c`, `wiphy_suspend`); with any trigger it stays associated, the IW61x driver activates the firmware's host sleep and arms the SDIO interrupt as a wake source, and reMarkable's own MEF filter (`wlan_generate_remarkable_custom_filter`) wakes the host on any TCP frame. The magic packet trigger itself programs nothing in the stock driver; `patches/0007` adds the filter. omarkable's product repository arms the trigger around each sleep (`omarkable-wakenet`, Settings > General > Wake from the network) and sends the packets with `tools/wake-tablet.sh`.

In full mode on a kernel with the patch, Wi-Fi connected, a computer on the same network with the wake tool set up:

```sh
uname -r                                          # 6.12.49-omarkable-3.29.1.0, a release with 0007
omarkable-display wake-net on                     # as the session user
setsid -f omarkable-display sleep 600             # sleeps; the RTC wakes it after 10 min if nothing else does
# on the computer, after 45 s:
tools/wake-tablet.sh --magic-only --wait 120      # expect: the tablet answers on port 22 after a few seconds
# back on the tablet:
journalctl -k -b | grep -E 'omarkable: wake on magic packet armed|PM: suspend (entry|exit)'
tail -n 5 /var/lib/omarkable/state/logs/user/display.log   # "woke_by_wifi": true, wakeup_irq = the 30b50000.mmc line of /proc/interrupts
```

On the stock kernel (or a release without 0007) the same `--magic-only` run should not wake the tablet (the RTC does, after 600 s), while `--tcp-only` should. If `--tcp-only` does not wake it on either kernel, the SDIO interrupt does not reach the SoC in deep sleep: read the SDIO host's `power/wakeup` while armed (`omarkable-settings-root wakenet status` prints it as `host_wakeup`; expect `enabled`) and the kernel log around `PM: suspend entry` for the driver's host-sleep messages before changing anything else.

## 8. The initramfs (`v6.12.49-omk4`): the plain slot first, then the chip's seal

What changed: since omk4 the kernel image carries a built-in initramfs whose only file is `/init` = `initramfs/omk-cryptinit.c` (static, the release's `omk-cryptinit` byte for byte). On a plain slot (no `omarkable/crypt.env`) it mounts `root=` read-only and starts `/sbin/init` with the kernel's arguments and environment, as the kernel did itself before; it prints nothing on that path. An encrypted slot (omarkable `docs/encryption-system.md`, not installed anywhere yet) is opened first with a CAAM-sealed trusted key. Every failure in `/init` prints one line on the console and in the kernel log and reboots, so an armed attempt falls back to the reMarkable software.

Visible differences on a plain slot, all expected: the kernel log says `Run /init as init process` (omk3: `Run /sbin/init as init process`), and `/` is mounted from `/dev/mmcblk0p3` instead of the kernel's `/dev/root` (`findmnt -no SOURCE /`). omarkable's slot identity reads the device number of `/` (179:3 either way), not that name.

### 8.1 Off the tablet (done for omk4)

- `bash initramfs/test-init-host.sh` on the build VM: `/init` (its `OMK_TEST` build) as PID 1 in a PID and mount namespace on loop devices, 15 checks: a plain slot reaches its `/sbin/init` as PID 1 with argv and environment and `/init` silent; an encrypted slot is unlocked, mapped (`crypt aes-xts-plain64 :64:user:omk:omk-root ... 1 sector_size:4096`, no key bytes in the table; `omk-boot` linear and read-only), started and logged; a wrong key, an unknown `crypt.env` version, a cipher outside the allow-list, a UUID mismatch, a slot without `/sbin/init`, a root that never appears (10 s) and no `root=` each end in exit 99 (a reboot on the tablet) with nothing started and no mapping left.
- `bash initramfs/mutants.sh`: 11 mutants (UUID check, plain slot as error, `sector_size`, argv, environment, a leftover mapping, a writable boot area, an unbounded wait, the `/sbin/init` check, the cipher allow-list, the version check), each killed after a green baseline.
- The real Image under QEMU's `imx8mm-evk` machine (same SoC; the tablet's rev F device tree with the eMMC host's compatible set to `fsl,imx7d-usdhc`, because QEMU's controller has no command-queue registers; an SD card image on the same host, so it is `mmcblk0`; U-Boot's own command line): results in "Results: omk4 off the tablet".

### 8.2 On the tablet: boot omk4 on today's plain slot (one armed attempt)

Needs the operator's go and the shared tablet lock. Full mode on root_b on omk3 (`slot_kernel_tag=v6.12.49-omk3`), the counters clean.

1. Baseline on omk3, in full mode (keep the output):

```sh
uname -r; cat /sys/devices/platform/lpgpr/{root_part,rootb_errcnt,swu_applied,boot_flow}   # b 0 1 regular
omarkable-kernel status
systemd-analyze; findmnt -no SOURCE,OPTIONS /
dmesg | grep -E 'Run .* as init process|Freeing unused kernel memory'
dmesg --level=err,warn | sed 's/^\[[ 0-9.]*\] //' | sort -u > /var/lib/omarkable/kernel/warn-omk3.txt
```

2. The files: copy the omk4 artifacts from the build VM's `~/omarkable-build/kernel-out.omk4` (the draft release's assets, byte for byte: compare with its `SHA256SUMS`) into `/var/lib/omarkable/kernel/v6.12.49-omk4/`, then there `sha256sum -c SHA256SUMS`. Keep the omk3 directory (the way back).

3. The pin, by hand as for omk3 (omarkable's `full/kernel-pin.env` stayed on omk3 until this test passed; product branch `wip/omk4` pins omk4 since 2026-12-26): `cp -p /usr/lib/omarkable/full/kernel-pin.env /usr/lib/omarkable/full/kernel-pin.env.omk3`, then write the omk4 values from section 8.4 into `/usr/lib/omarkable/full/kernel-pin.env`.

4. Switch with the kernel choice (it arms `rootb_errcnt=2` before anything changes, then restarts):

```sh
omarkable-kernel set omarkable                       # the plan: v6.12.49-omk4, fitImage b2d950ec09cb..., arms one attempt
omarkable-kernel set omarkable --execute --plan-id ID --confirm "KERNEL root_b"
```

Note the time of `--execute` and the time `ssh omk-full true` first answers again (omk3: 28 s, uptime 16 s at the first answer). If SSH does not come back within 12 minutes but `ssh omk-tablet` does, the start failed and the counter fell back: from the reMarkable side read root_b's journal if it keeps one, then section 4 with the omk3 files (`omarkable-kernel set omarkable` with the omk3 pin, or the stock `fitImage.stock`).

5. Checks on omk4 (each against the baseline from step 1):

```sh
uname -a                                             # 6.12.49-omarkable-3.29.1.0 #1 SMP PREEMPT Mon Nov  2 19:17:38 UTC 2026
cat /sys/devices/platform/lpgpr/{rootb_errcnt,boot_flow}   # 0 regular
journalctl -b -u omarkable-boot-ok | tail -1         # boot-ok: root_b acknowledged
omarkable-kernel status                              # slot_kernel_tag=v6.12.49-omk4, slot_kernel_check=ok
dmesg | grep -E 'Unpacking initramfs|Trying to unpack|Run /init as init process|omk-cryptinit'   # Run /init; no omk-cryptinit line
findmnt -no SOURCE,OPTIONS /                         # /dev/mmcblk0p3, rw after systemd's remount
systemd-analyze                                      # kernel and userspace times against omk3's
dmesg --level=err,warn | sed 's/^\[[ 0-9.]*\] //' | sort -u | diff /var/lib/omarkable/kernel/warn-omk3.txt - || true
bash /var/lib/omarkable/busfreq/verify.sh            # omarkable tools/bench/busfreq/verify.sh: session, panel refresh, Wi-Fi, USB
```

Pass: all of the above as on omk3, the boot acknowledged at the first attempt, no new kernel warning, `systemd-analyze`'s kernel time within about 0.1 s of omk3's (the archive is 258 KB gzipped).

6. Wake from the network on omk4 (patch 0007, section 7): run section 7's steps once with `tools/wake-tablet.sh --tcp-only` (must wake: it already did on omk3) and once with `--magic-only` (must wake on omk4; on omk3 the RTC woke it after 600 s). Record `woke_by_wifi` and the wake IRQ for both.

### 8.3 On the tablet: the CAAM seal and unseal on throwaway data

In full mode on omk4 (step 8.2 passed), as root. omarkable's `full/crypt/spike-tablet.sh` (from omarkable main) with this release's `omk-cryptinit` next to it; it touches no slot or partition: a key in its own keyring, a 64 MiB RAM file, and for `bench` one throwaway file in `omarkable/` on the data partition, all removed by its EXIT trap.

```sh
mkdir -p /tmp/omk-cryptsys-bin
cp /var/lib/omarkable/kernel/v6.12.49-omk4/omk-cryptinit /tmp/omk-cryptsys-bin/    # copied from the Mac with spike-tablet.sh
OUT=/tmp/omk-cryptsys /tmp/omk-cryptsys-bin/spike-tablet.sh info
OUT=/tmp/omk-cryptsys /tmp/omk-cryptsys-bin/spike-tablet.sh seal
```

Pass (`/tmp/omk-cryptsys/log.txt`): a blob of 224 hex characters; the ciphertext on the loop device differs from the plaintext; the second open from the same blob reads the plaintext back (`same`); the blob with one changed digit is refused by the CAAM; `insecure_test_key_lines=0` before and after (blobs use this chip's own key). `spike-tablet.sh bench` afterwards fills omarkable `docs/encryption-system.md` section 6 (about 10 minutes). Copy `/tmp/omk-cryptsys` to the Mac and record the result here and in omarkable `docs/encryption-system.md` sections 3.1, 6 and 9.2.

Not in this step: an encrypted slot. Encrypting root_b is the installer lane's work and needs the operator's go; this kernel only makes it possible.

### 8.4 The pin for the test (omk4 values)

```
# omk4 test pin (docs/testing.md section 8.4), for the slot's /usr/lib/omarkable/full/kernel-pin.env only;
# omarkable's full/kernel-pin.env on main stays on omk3 until the device test passes.
OMK_KERNEL_REPO=peconi/omarkable-kernel
OMK_KERNEL_TAG=v6.12.49-omk4
OMK_KERNEL_COMMIT=2738f5c3ea3474a6a918acdc80d4b6cd5b3bef9a
OMK_KERNEL_RELEASE=6.12.49-omarkable-3.29.1.0
OMK_KERNEL_STOCK_RELEASE=6.12.49+git-imx8mm-ferrari-geadc2c7b4701
OMK_KERNEL_STOCK_OS=3.29.1.0
OMK_KERNEL_FITIMAGE=fitImage
OMK_KERNEL_FITIMAGE_SHA256=b2d950ec09cb91abfefaf23b3c98a6088a22b270702ba16bcc8d4d9b0edebb33
OMK_KERNEL_FITIMAGE_BYTES=14527968
OMK_KERNEL_GPU_FITIMAGE=fitImage-gpu
OMK_KERNEL_GPU_FITIMAGE_SHA256=72014ed5f829c73ec7279e32640de152841e8255dc6dc82d9e2fda6c3499b175
OMK_KERNEL_GPU_FITIMAGE_BYTES=14526616
OMK_KERNEL_MODULES=modules-6.12.49-omarkable-3.29.1.0.tar.gz
OMK_KERNEL_MODULES_SHA256=4bc56312bd0f6352ef56c3aad4656da1d5435a576b438b3d2eed48eacda366f0
OMK_KERNEL_MODULES_BYTES=3811008
OMK_KERNEL_SHA256SUMS_SHA256=5ea6a7c674f3c530f218617263cab22e84dfde4aa97e4e53959c5258e49dd000
```

Back to omk3: `cp -p /usr/lib/omarkable/full/kernel-pin.env.omk3 /usr/lib/omarkable/full/kernel-pin.env`, then `omarkable-kernel set omarkable` (plan, then `--execute`).

## Results 2026-12-25

Tablet: reMarkable Paper Pro, stock OS 3.29.1.0 on root_a, omarkable full mode on root_b (freshly installed by the round trip, first-run screen). Artifacts from docs/build-log.md (both 2026-12-25 entries).

### The stock-modules set on the stock kernel

Full mode runs the stock kernel unchanged, so the set was loaded there (`uname -r` `6.12.49+git-imx8mm-ferrari-geadc2c7b4701`), from a scratch directory (`/var/lib/omarkable/kernel/stockmods`, the tarball sha256 `739134f312a7...`, whose `.ko` files are byte-identical to the published `684681b6af3f...`), in `load-order.txt` order with `insmod ./ready/NAME.ko` and `modprobe` for the stock dependencies, then unloaded in reverse:

```
stock usbcore: already loaded
mii.ko: insmod ok            usbnet.ko: insmod ok        cdc_ether.ko: insmod ok
cdc_ncm.ko: insmod ok        cdc_subset.ko: insmod ok    stock bluetooth: modprobe ok
hidp.ko: insmod ok           ip6_udp_tunnel.ko: insmod ok
stock poly1305_neon: modprobe ok                         stock chacha_neon: modprobe ok
libchacha20poly1305.ko: insmod ok                        libcurve25519.ko: insmod ok
loop.ko: insmod ok           net1080.ko: insmod ok       r8153_ecm.ko: insmod ok
rfcomm.ko: insmod ok         tun.ko: insmod ok           udp_tunnel.ko: insmod ok
stock libcurve25519_generic: modprobe ok                 wireguard.ko: insmod ok
zaurus.ko: insmod ok
[ 1570.718975] mii: module verification failed: signature and/or required key missing - tainting kernel
[ 1570.810606] Bluetooth: HIDP (Human Interface Emulation) ver 1.2
[ 1570.909762] loop: module loaded
[ 1570.939641] Bluetooth: RFCOMM ver 1.11
[ 1570.949266] tun: Universal TUN/TAP device driver, 1.6
[ 1570.998560] wireguard: WireGuard 1.0.0 loaded. See www.wireguard.com for information.
crw-rw-rw- 1 root root 10, 200 Dec 24 23:25 /dev/net/tun
  7 loop                                      (/proc/devices)
5: omk-wg0: <POINTOPOINT,NOARP> mtu 1420 ...  (ip link add omk-wg0 type wireguard; deleted again)
```

No `disagrees about version of symbol`, no unknown symbol: every CRC the build fitted was accepted by the stock kernel. Every module unloaded again (`rmmod` ok for all 21 the script loaded, plus `libchacha`, which `modprobe chacha_neon` had pulled in), leaving the same 33 modules as before. The only trace is the taint flag E (8192: an unsigned module), cleared by the next start. vkms and drm_shmem_helper were not loaded again (a second DRM card next to the live session); the spike's byte-identical copies loaded on 2026-12-24.

### omarkable's kernel in full mode (section 1)

Two builds were booted, each with one armed attempt (`rootb_errcnt=2`); docs/build-log.md has both. Build 1: `fitImage` `3285fd0d325b...` (repository `bffe7ae`). Build 2: `fitImage` `54db74826adf...` (repository `e7377ad`: build 1 plus `NVMEM_SYSFS` and `patches/0003`, section 2.1); its modules tarball is byte-identical to build 1's (`04db2bc42517...`). root_b is left on build 2.

Preparation (section 0, in full mode on the stock kernel): `sha256sum -c` of the copied artifacts; `/boot/fitImage.stock` made with `cp -p` and checked against `fitimage_sha256` in `/usr/lib/omarkable/full/stock-pin.env` (`ae22c791c4f3...`); the modules unpacked into a staging directory and moved to `/usr/lib/modules/6.12.49-omarkable-3.29.1.0` (`/lib` stayed the `usr/lib` symlink); the stock modules directory still passed `sha256sum -c` against full mode's manifest; `modinfo -k 6.12.49-omarkable-3.29.1.0` found tun, loop, hidp, usb-storage, exfat, r8152, wireguard, iw61x_sdw61x and btnxpuart. Then per build: copy to `/boot/fitImage.new`, `mv` over `/boot/fitImage`, sha256 read back, `echo 2 > rootb_errcnt`, `omarkable-reboot --yes` (from a script started over SSH).

Build 1, restarted 04:29:56 UTC, SSH answered at 04:30:49, read at 04:31 (the stock kernel's values in the same session, read just before, in brackets):

```
Linux omarkable 6.12.49-omarkable-3.29.1.0 #1 SMP PREEMPT Mon Nov  2 19:17:38 UTC 2026 aarch64 GNU/Linux
Linux version 6.12.49-omarkable-3.29.1.0 (omarkable@omarkable-kernel) (aarch64-linux-gnu-gcc (Ubuntu 13.3.0-6ubuntu2~24.04.2) 13.3.0, GNU ld (GNU Binutils for Ubuntu) 2.42) #1 SMP PREEMPT Mon Nov  2 19:17:38 UTC 2026
root=/dev/mmcblk0p3
root_part=b roota_errcnt=0 rootb_errcnt=0 swu_applied=1 swu_status=0 boot_flow=regular
tainted 0; systemctl is-system-running: running; systemctl --failed: none
boot-ok: root_b acknowledged
omarkable-session sshd iwd systemd-networkd omarkable-usb-gadget: active
panel ready: 52 display interrupts since the bridge started          [58]
idle 10 s: 0 lcdif frames                                            [0]
forced full refresh: 178 lcdif frames in 6 s                         [177]   (echo full > /run/user/1000/omarkable-panel.ctl)
wlan0 inet <LAN address>/24; iwctl: connected, RSSI -62 dBm; ping -I wlan0 1.1.1.1: 2 of 2
/proc/bus/input/devices: snvs-powerkey, Hall effect sensors, Elan marker input, Elan touch input, rM_Keyboard
sway (libinput): keyboard rM_Keyboard, touch Elan touch input, tablet_tool Elan marker input, switch Hall effect sensors
elants_spi spi1.1: fw current: 0x6712, file: 0x6712, id: 0x4100
rm_hwmon_keyboard rm_hwmon_keyboard.3.auto: Device rM_Keyboard registered. FW: 1.2, SHA: 52fd62e
lsmod: the same 33 modules as under the stock kernel
```

Keyboard, touch and pen: the drivers probed and read their controllers' firmware versions, and the session's libinput opened all three devices; nobody touched the tablet overnight, so no real key, touch or pen events were recorded. Kernel log against the stock kernel's (sorted unique lines, addresses masked): only the stock kernel loads `Build time autogenerated kernel key` (ours does not sign); only ours prints `hid: raw HID events driver` (`HIDRAW=y`) and, once at 3.6 s, `rm_hwmon serial0-0: Command 0x40 in endpoint 0x1 is not supported. Discarding message` (reMarkable's hwmon microcontroller driver; keyboard, sensors and charger worked; not seen under the stock kernel that night).

Our drivers (`modprobe`, a proof, `modprobe -r`), the same result on both builds:

```
modprobe tun loop hidp usb-storage uas exfat vfat r8152 cdc_ether cdc_ncm ax88179_178a wireguard: ok, each
tun: Universal TUN/TAP device driver, 1.6        ip tuntap add dev omk-tun0 mode tun: created and deleted
loop: module loaded                              losetup: /var/lib/omarkable/kernel/loop-test.img on /dev/loop0
Bluetooth: HIDP (Human Interface Emulation) ver 1.2
usbcore: registered new interface driver usb-storage / uas / r8152 / cdc_ether / cdc_ncm / ax88179_178a
wireguard: WireGuard 1.0.0 loaded.               ip link add omk-wg0 type wireguard: created and deleted
vfat on /dev/loop0: read back after remount: omarkable vfat test
exfat on /dev/loop0: read back after remount: omarkable exfat test
modprobe -r (all 12) and rmmod of the leftover dependencies: ok; tainted 0
```

The vfat and exFAT images (16 MiB each) were made on the build VM with dosfstools and exfatprogs, mounted read-write over loop on the tablet, written, remounted read-only and read back. `bsg` (pulled in by `scsi_mod`) stays loaded until the next start: it has no module exit (`block/bsg.c`, `device_initcall`). No USB device was plugged in, so the USB drivers only registered.

Build 2, restarted 05:14:56, SSH at 05:15:42: the same values (panel ready 59 interrupts, forced full refresh 178 frames, Wi-Fi connected, the same input devices and modules, tainted 0), the same driver results, plus section 2.1. A last armed restart at 05:17:20 left the tablet clean: acknowledged, panel ready 51, Wi-Fi connected, `firstrun.done` absent and the first-run welcome screen on the panel (grim as `omk`: "Welcome to omarkable", "Get started").

### Quad or QuadLite (section 2.1)

`tools/ocotp-variant.sh` on build 2:

```
kernel: 6.12.49-omarkable-3.29.1.0
nvmem file: -r--r--r-- 1024 bytes; force_ro attribute: none (no write operation)
imx_ocotp_write: absent from the running kernel (no fuse write path)
offset mapping: words 0x4/0x8 equal soc0/serial_number (match; value not printed)
TESTER4 (OCOTP 0x450, nvmem 0x14): 0x001e0000
  bits 1:0 (core count) = 0   bits 20:18 (Lite: video engine fused off) = 7
U-Boot's decoding: i.MX 8M Mini QuadLite   (nproc: 4)
for reference: TESTER3 (0x440, nvmem 0x10, speed grade field) = 0x60000300
```

**The tablet is an i.MX 8M Mini QuadLite** (`MIMX8MM5`): four Cortex-A53 cores, video engine fused off. Checks behind it: the offset mapping matched the unique ID in `soc0/serial_number`, and independently `TESTER3` 0x60000300 decodes to speed grade 3 and market segment 0 (bits 9:8, 7:6), exactly what the kernel's cpufreq driver read through its own nvmem cell (`imx-cpufreq-dt: cpu speed grade 3 mkt segment 0 supported-hw 0x8 0x1`). `imx_ocotp_write` is in reMarkable's kernel (the tablet's `/proc/kallsyms`, copied 2026-12-24) and in our stock-config build's `System.map`, and in neither build 2's `System.map` nor the running kernel. The VPU probe (2.2) was not run: on a QuadLite nothing should touch the video engine, and its device-tree half cannot answer on this U-Boot (section 2). No fuse was written, and nothing in this procedure can write one.

A side effect of `NVMEM_SYSFS`: the SNVS low-power registers (boot counters and slot bits; battery-backed, not fuses) also appear, as `/sys/bus/nvmem/devices/30370000.snvs:snvs-lpgpr0/nvmem` (16 bytes, `-rw-r--r--`). Root could already write the same bits through reMarkable's `lpgpr` attributes, and nothing written there is permanent.

### State left on the tablet

Full mode on root_b, first-run welcome screen. `/boot/fitImage` = build 2 (`54db74826adf...`), `/boot/fitImage.stock` = reMarkable's (`ae22c791c4f3...`); `/lib/modules` holds both releases, the stock one unchanged; no `/etc/modprobe.d/omk-vpu-probe.conf`; the vpu-probe images are deleted from the tablet; `/var/lib/omarkable/kernel` keeps `fitImage`, the modules tarball, `SUMS.tablet` and the test scripts. `root_part=b rootb_errcnt=0 swu_applied=1 swu_status=0 boot_flow=regular`.

While `/boot/fitImage` is ours, `install-full.sh switch` from the reMarkable side refuses with `root_b does not match its manifest; reinstall` (read in `switch_preflight()`, not run tonight: its read-only check runs `sha256sum -c` over the stock manifest, which lists `boot/fitImage`). `omarkable-reboot-to-remarkable` is not affected (by its code it checks only root_a; not run tonight). Before switching back from the reMarkable, put the stock kernel back: in full mode `cp /boot/fitImage.stock /boot/fitImage.new && sync && mv /boot/fitImage.new /boot/fitImage && sync`, or from the stock side as in section 4.


## Results 2026-12-25: memory bus (section 6, release `v6.12.49-omk2`)

Tablet: as above, full mode on root_b, the same desktop (bar, front light 818 of 2047, Wi-Fi associated, the Marker in its holder), the USB cable to a computer throughout; the USB data role was switched off where a row says so (the tablet reached over Wi-Fi meanwhile). Scripts: omarkable `tools/bench/busfreq/`. Times are local (EST).

### Who holds the bus (omk1, read from source and sysfs)

- With the cable in, `time_in_mode` read High only since boot. Runtime PM at idle: `32e40000.usb` (the USB controller) `active`; LCDIF, the DSI bridge, the eMMC host (`30b40000.mmc`) and the second USB controller `suspended`; the Wi-Fi host (`30b50000.mmc`) `active` but exempt (`fsl,no-bus-freq`). `/dev/cpu_dma_latency` read 2000000000 (no CPU latency request), and `/sys/class/dma` does not exist: `CONFIG_DMADEVICES` is off, so the HWMON UART's `imx_uart_dma_init()` fails and releases its request at once. The only idle holder is the USB controller.
- USB data role off (`ci_hdrc.0-role-switch` = `none`): the controller runtime-suspended and the bus was Low 7.9 s later (`time_in_mode` Low 0 to 789). The DRAM rail (PCA9450 BUCK3) read 950000 uV at High and 800000 uV at Low.
- Memory at each point (`dd if=/dev/zero of=/dev/null bs=8M`): 400 MiB in 76 ms at High (5.5 GB/s), 1331 ms at Low (0.3 GB/s).
- The stock OS has the same drivers, configuration and device tree (`ferrari_defconfig`, `CONFIG_DMADEVICES` off), so by source it reaches Low on battery the same way; its own `time_in_mode`, like ours, was only ever read over the cable.

### Power: the bus alone (omk1, USB data off, 06:03 to 06:09)

`power-sample.sh 60`, balanced profile, no panel update in either window, battery current within 3 mA of zero: scaling off (forced High) 2058 mW at the charger input, scaling on 1592 mW (the bus Low except for the minute clock): 466 mW, 23 %.

### Latency (`latency.sh`, keys into the Type Folio node, 8 s apart)

| Kernel | Bus | Median | p90 | Keys at Low (DRAM rail at the key) |
| --- | --- | --- | --- | --- |
| omk1 | forced High | 26.4 ms | 27.3 ms | 0 of 12 |
| omk1 | scaling | 318.1 ms | 339.4 ms | 10 of 12 (those took 313 to 362 ms; the other two 25 to 27 ms) |
| omk2 | forced High | 26.4 ms | 27.7 ms | 0 of 12 |
| omk2 | scaling, input boost on | 75.5 ms | 79.3 ms | 8 of 12 (65 to 80 ms; the other four 26 to 27 ms) |

The boost removes most of the penalty; what is left is the switch itself: Low to High through `enable` took 15 to 21 ms (three readings), with all cores held while the DDR controller changes frequency, plus the work done before it completes.

### omk2 on the tablet

- `omarkable-kernel set omarkable` with the omk2 files in `/var/lib/omarkable/kernel/v6.12.49-omk2` (pin synced with `device/omk-sync.sh`, dry run first: `changed: full/kernel-pin.env` only): executed 07:01:04, `boot-ok: root_b acknowledged` 07:01:29, `rootb_errcnt` 0, `slot_kernel_tag=v6.12.49-omk2`, `slot_kernel_check=ok`. Agents' wake lock re-armed.
- `verify.sh`: `holders` at idle `holder 32e40000.usb High 1` only (during the session start also LCDIF, DSI and the eMMC); `input_boost=Y`, `busfreq_high=Y`; the `busfreq` handler on the power key, the Marker, the touch screen and the Type Folio (not on the Hall sensors, which report switches only); a full refresh through the bridge (`updates_full` 1 to 2, 178 LCDIF frames; omk1 the same check: 177); one injected key and two injected pen hover events counted as boosts; Wi-Fi associated, the gateway answered (4.7 ms); USB networking up; the same 13 kernel warnings as omk1, none new.
- Deep suspend (`suspend.sh`, omarkable's own helper with a 60 s RTC alarm), twice (07:18 and 08:12): each time the e-paper PMIC refused the first attempts (`vpdd timer running`, as known), then two deep suspends of 60 s, all four woken by IRQ 21 (`rtc alarm`; `suspend_stats` success 4); afterwards Wi-Fi and USB up, a full refresh drawn, `holders` back to the USB controller only. omk1 slept twice per run the same way (05:09 that night). During the first resume the NFC pen charger refused one I2C message (`ctn730-rm 5-0028: failed sending (-6)`); the bus is held High through every suspend and resume by busfreq's own PM notifier, and the second run did not repeat it.
- `ci_hdrc_imx.busfreq_high=N`, role cycled: the bus Low with the cable in (`mode Low`, no holder; udc `configured`, `usb1` up); SSH over USB worked, ping 2.0 ms against 1.2 ms with `Y`, `scp` of the 14.2 MB fitImage 0.75 s and 1.99 s (18.9 and 7.1 MB/s, the slower one running at Low) against 0.73 s twice (19.4 MB/s) with `Y`; sha256 intact. Set back to `Y`.

### Power per profile at the charger input (`prof.sh`, 120 s per profile, battery current within 3 mA of zero)

| Session | USB | Bus at idle | balanced | saver | performance |
| --- | --- | --- | --- | --- | --- |
| omk1, 06:27 to 06:44 | data off | Low 86 to 93 % | 1438 mW | 1179 mW | 1791 mW |
| omk1 | link up | High 100 % | 2038 mW | 1870 mW | 2193 mW |
| omk2, 07:32 to 07:58 | data off | Low 83 to 92 % | 1220 mW | 985 mW | 1216 mW |
| omk2 | link up, `busfreq_high=Y` | High 100 % | 1582 mW | 1483 mW | 1876 mW |
| omk2 | link up, `busfreq_high=N` | Low 87 to 92 % | 1048 mW | 974 mW | 1542 mW |

Compare within one session: the same state (link up, High) drew 0.3 to 0.46 W more in the omk1 session, with the same code on that path, most likely the Marker's NFC charger (read Full during the omk2 session, not recorded in the omk1 session). The first omk2 run after the restart (07:06) is not in the table: the charger had started a top-up at 100 % and put 98 mA into the battery (2531 mW at the input); the runs above waited until the battery current stayed within 15 mA for 60 s. The bus alone (omk2, 07:59 to 08:10, USB data off, balanced, 356 or 357 panel frames in every window, the Marker full): forced High 1521 and 1466 mW, scaling 1033 and 1035 mW: 460 mW (31 %), as on omk1 (466 mW).

### State left on the tablet

Full mode on root_b on `v6.12.49-omk2` (`slot_kernel=omarkable`, fitImage `9633f5967a03...`), `busfreq_high=Y` and `input_boost=Y` (the defaults), the USB data role `device`, the balanced profile, the omk-agent wake lock armed; `/var/lib/omarkable/kernel/v6.12.49-omk2` holds `fitImage`, `fitImage-gpu`, the modules tarball and `SHA256SUMS`; the measurement scripts and logs in `/var/lib/omarkable/busfreq`.

## Results 2026-12-25: USB (release `v6.12.49-omk3`)

Tablet: as above, full mode on root_b, moved from `v6.12.49-omk2` with omarkable's kernel choice; the USB cable to a MacBook (Apple silicon) throughout. Artifacts: docs/build-log.md, build 4. Times are local (EST).

- `omarkable-kernel set omarkable` with the omk3 files in `/var/lib/omarkable/kernel/v6.12.49-omk3` (`sha256sum -c` there, the pin hand-copied into the slot) planned `rootb_errcnt=2` first; executed 11:02:11, SSH answered 28 s later (uptime 16 s), `boot-ok: root_b acknowledged` 11:02:38; `rootb_errcnt` 0, `slot_kernel_tag=v6.12.49-omk3`, `slot_kernel_check=ok`, `fitimage_sha256=cf05ea93ddce...`. Agents' wake lock re-armed.
- `uname -a`: `6.12.49-omarkable-3.29.1.0 #1 SMP PREEMPT Mon Nov  2 19:17:38 UTC 2026 aarch64`. `modules.builtin` of the running kernel lists `usb_f_mass_storage.ko`.
- omarkable `tools/bench/busfreq/verify.sh`: `system=running`, `input_boost=Y`, `busfreq_high=Y`, one injected key counted as a boost; Wi-Fi associated (-66 dBm), the gateway answered (5.5 to 13.4 ms); USB networking up (`usb1`, udc `configured`). Panel: two forced full refreshes through the bridge, 177 LCDIF frames each (`updates_full` 2 to 3 to 4); at idle, 0 frames in 10 s and `holders` the USB controller only (in the first minute after the start and after the wake the session was still drawing). Kernel warnings: the 13 known ones plus once `elants_spi spi1.1: unknown packet: 0 0` (the touch controller, 43 s after the start), not repeated.
- The new modules, `modprobe` then `modprobe -r`: `ntfs3` (in `/proc/filesystems`), `rndis_host`, `ipheth`, `cdc-acm`, `usbserial`, `ftdi_sio`, `cp210x`, `ch341`: each loaded and registered (`usbserial: USB Serial support registered for FTDI USB Serial Device`, `cp210x`, `ch341-uart`), each unloaded; tainted 0 before and after. No device was plugged in.
- The USB drive function without a module (omarkable `docs/usb.md` section 5.1): `omarkable-usbmode drive` bound the mass-storage gadget, macOS asked to allow the accessory, after Allow the Mac mounted the 64 MB FAT drive read-write and wrote to it, `diskutil eject` was clean, and the automatic return brought SSH over the cable back 128 s after the switch.
- Deep suspend (`suspend.sh`, a 60 s RTC alarm): the e-paper PMIC refused the first attempts (`vpdd timer running`, as known; `pmic_wait_s` 30.8), then a deep suspend 11:08:22 to 11:09:22 woken by IRQ 21 (`rtc alarm`), `suspend_stats` success 1; afterwards Wi-Fi up, SSH over USB, the panel drawing.

### State left on the tablet

Full mode on root_b on `v6.12.49-omk3` (`slot_kernel=omarkable`, fitImage `cf05ea93ddce...`), the omk2 files kept in `/var/lib/omarkable/kernel/v6.12.49-omk2` (the way back is `omarkable-kernel set omarkable` with the omk2 pin), `busfreq_high=Y`, the desktop up, the omk-agent wake lock armed.

## Results: omk4 off the tablet (2026-12-25)

Before the device test (its results: "Results 2026-12-26: omk4 on the tablet", below). Build: docs/build-log.md, build 5.

### `/init` as PID 1 on the build VM (section 8.1)

`initramfs/test-init-host.sh`, Ubuntu 24.04 x86_64, the `OMK_TEST` build of the same source:

```
PASS plain slot reaches its /sbin/init as PID 1, argv and environment passed on
PASS plain slot: /init silent, as the kernel was
PASS encrypted slot unlocked, switched, /sbin/init is PID 1
PASS unlock time logged: in 5 ms
PASS omk-root table: crypt, key by name only, sector_size 4096
PASS no raw key in the table
PASS omk-boot: linear over the boot area, read-only
PASS wrong key: refused (exit 99), nothing started
PASS wrong key: omk-root not left behind
PASS invalid crypt.env: refused
PASS cipher outside the allow-list: refused
PASS UUID mismatch: refused
PASS no /sbin/init: refused (exit 99)
PASS root never appears: refused after 10 s (exit 99)
PASS no root=: refused (exit 99)
RESULT pass=15 fail=0
```

No device-mapper name, loop device or scratch directory was left on the VM. `initramfs/mutants.sh`: baseline 15 of 15, then `MUTANTS total=11 killed=11 survived=0 errors=0` (uuid, plain, sector, argv, env, leftover, bootrw, wait, noinit, cipher, version; the unbounded wait is killed by the test's 30 s bound).

### The real Image under QEMU (section 8.1)

QEMU 11.2 on the Mac, machine `imx8mm-evk` (i.MX 8M Mini, 4 Cortex-A53, 2 GiB), `-kernel` the omk4 `Image` (`203e2860cdb5...`, image 0 of the release's `fitImage`), `-dtb` the tablet's rev F tree from the release with one change (the eMMC host `mmc@30b40000` gets the compatible `fsl,imx7d-usdhc`: with `fsl,imx8mm-usdhc` the driver initialises the command queue engine, whose registers QEMU does not emulate, and the probe dies with an external abort), an SD card image on that host (so it is `mmcblk0`, as the eMMC is on the tablet) with a GPT of three partitions and an ext4 on p3 whose `/sbin/init` is a small static program that prints what it sees and powers off, and U-Boot's own command line (`console=ttymxc1,115200 root=/dev/mmcblk0p3 rootwait=5 quiet ro rootfstype=ext4 panic=2 trusted.source=caam ...`). Without `quiet` the kernel logs `Run /init as init process` 0.69 s after the start (omk3: `Run /sbin/init`).

| Run | Result |
| --- | --- |
| omk4, plain slot | `REACHED pid=1 id=plain-system argv0=/sbin/init argc=1 term=linux root=ext4:/dev/mmcblk0p3`, `/dev` the devtmpfs `/init` mounted and moved; powered off at 1.0 s |
| omk3 (control), the same card | `REACHED pid=1 ... argv0=/sbin/init argc=1 term=linux root=ext4:/dev/root`; the same apart from the root's device name |
| omk4, `root=/dev/mmcblk0p9` (a partition that does not exist) | `omk-cryptinit: cannot start this system: the root partition did not appear`, then `restarting: the boot loader counts this start as failed ...`, `reboot: Restarting system` 5 s later |
| omk4, a card whose p3 is a boot area with a `crypt.env` and a random blob | `omk-cryptinit: the CAAM did not unseal the key (No such device)` (QEMU has no CAAM: the driver's job rings fail to probe), `cannot start this system: could not open the encrypted system`, reboot 5 s later |

The bounded wait took 20.4 s instead of 10 s under emulation; the system's init on the same QEMU measured 20 sleeps of 100 ms at 3.75 s on omk4 and 3.90 s on omk3, so every sleep there runs at about half speed, kernel or initramfs alike (10 s on the build host, above). What QEMU cannot show: the CAAM unseal, the tablet's eMMC, U-Boot's FIT handling, the panel and Wi-Fi; those are section 8.2 and 8.3.

## Results 2026-12-26: omk4 on the tablet (section 8.2, release `v6.12.49-omk4`)

Tablet: as above, full mode on root_b on `v6.12.49-omk3` before the test, the USB cable to a MacBook (Apple silicon), the magic packets sent from a Mac mini on the same Wi-Fi network. Times are local (EST). The slot's pin was product branch `wip/omk4`'s `full/kernel-pin.env` (the values of section 8.4, sha256 `0b0bfd655a36...`), copied in by hand; omk3's kept as `kernel-pin.env.omk3`.

- **Baseline (step 1)**, omk3: `b 0 1 regular`, `slot_kernel_tag=v6.12.49-omk3`, check ok; `systemd-analyze` 314 ms (kernel) + 15.553 s, the desktop on the panel at 15.64 s. That session had run 7 hours and read `degraded` (`polkit.service` and `user@1000.service` failed); both were gone after the restart and are not kernel related.
- **Files (step 2):** the draft's assets downloaded fresh: `shasum -a 256 -c SHA256SUMS` 8 of 8, each file's sha256 equal to the build VM's `~/omarkable-build/kernel-out.omk4` and to docs/build-log.md, build 5; on the tablet `sha256sum -c` 5 of 5 in `/var/lib/omarkable/kernel/v6.12.49-omk4`, `SHA256SUMS` `5ea6a7c674f3...`.
- **Switch (step 4):** `omarkable-kernel set omarkable` planned `rootb_errcnt=2` first (plan `06f4f59bca604ff4`); executed 10:36:59 from a transient unit. The USB link went down 9.6 s later and came back at 27.5 s, SSH answered 28.8 s after the execute (omk3: 28 s), the desktop was on the panel at 34.0 s (uptime 15.56 s), `boot-ok: root_b acknowledged` at 10:37:33: the first attempt.
- **Checks (step 5):**

```
Linux omarkable 6.12.49-omarkable-3.29.1.0 #1 SMP PREEMPT Mon Nov  2 19:17:38 UTC 2026 aarch64 GNU/Linux
root=/dev/mmcblk0p3; root_part=b roota_errcnt=0 rootb_errcnt=0 swu_applied=1 swu_status=0 boot_flow=regular; tainted 0
slot_kernel_tag=v6.12.49-omk4, slot_kernel_check=ok, fitImage sha256 b2d950ec09cb...
[    0.237304] Run /init as init process            (omk3: Run /sbin/init); no omk-cryptinit line
/: /dev/mmcblk0p3 rw,noatime, device 179:3
systemd-analyze: 303 ms (kernel) + 15.493 s (userspace)    [the omk3 start that morning: 314 ms + 15.553 s]
systemctl is-system-running: running; no failed units
/home/omk on omarkable-rmhome (the data partition); storage.log: no error line
wlan0 connected, -56 dBm, the gateway answered 2 of 2; usb1 up, udc configured (SSH over the cable)
busfreq verify.sh: system=running, input_boost=Y, busfreq_high=Y, one injected key counted as a boost, holder 32e40000.usb only
grim (as omk): the desktop, the bar, the wallpaper, workspace 1, no windows
```

Kernel warnings of the first 120 s (the journal of each start, sorted unique, numbers masked), omk4 against the omk3 start of the same morning: the same 9 lines, plus once `rm_hwmon serial0-0: Command 0x40 in endpoint 0x1 is not supported. Discarding message` at 4.1 s (reMarkable's hwmon microcontroller driver, which omk4 does not change; build 1 logged the same line on 2026-12-25, "Results 2026-12-25"). The kernel time is 11 ms shorter than omk3's, inside the 0.1 s of step 5.

- **Wake from the network (step 6, section 7):** Wake on LAN On through the setting (`omarkable-display wake-net on`), no agent hold, each sleep through the product path: an RTC alarm armed first (`rtcwake -m no -s 200`), then `omarkable-display sleep 180` as the session user from a transient unit (the helper re-arms the RTC 180 s after the suspend). The packets came from the Mac mini (`tools/wake-tablet.sh --via macmini --magic-only` or `--tcp-only`); the time to SSH was taken over the USB cable, which does not wake the tablet (the omk3 round on 2026-12-26 slept through a minute of pings over it). Every suspend logged `wlan: omarkable: wake on magic packet armed`.

| Round | Sent | Asleep before the packet | Woken by | SSH after the packet |
| --- | --- | --- | --- | --- |
| 1 | a magic packet for a wrong MAC (last byte changed), 9 s after the suspend; then the real one | 77 s (69 s after the wrong one) | IRQ 200 (`mmc1`, the SDIO Wi-Fi card), `hs_wakeup_reason = MAGIC PATTERN`, 1.1 s after the real packet | 5.6 s |
| 2 | magic packet | 8 s | IRQ 200, `MAGIC PATTERN`, 0.1 s | 5.6 s |
| 3 | void: the suspend woke by itself 1 s after entry (IRQ 200, `hs_wakeup_reason = NON-MASKABLE EVENT`, no Wi-Fi disconnect in the journal), 45 s before the packet | | | |
| 4 | magic packet | 35 s | IRQ 200, `MAGIC PATTERN`, 1.1 s | 5.6 s |
| 5 | TCP nudge only (`--tcp-only`) | 15 s | IRQ 200, `MAGIC PATTERN`, 0.6 s | 5.8 s |

`/sys/power/pm_wakeup_irq` read 200 after each of these wakes; the RTC alarm (180 s after the suspend) was never reached. The seconds from packet to IRQ compare the tablet's clock with the MacBook's and include the ssh start on the Mac mini; the SSH column is the MacBook's clock alone. The firmware names the TCP nudge's wake `MAGIC PATTERN` too, so that reason means any match of the host-sleep filter table, reMarkable's TCP entry included; what isolates `patches/0007` is that `--magic-only` sends UDP only, that the same packet for a wrong MAC left the tablet asleep, and that on omk3 the same `--magic-only` packet did not wake it (the RTC did, 180 s later; omarkable QA pass 2026-12-26), while the TCP nudge did. Round 3 shows a wake source to watch: one of five deep suspends ended on a firmware event a second after it began; not reproduced in the other four.

Pass: the boot acknowledged at the first attempt, every check as on omk3, no new kernel warning from omk4's changes, the magic packet woke the tablet 3 times out of 3 and the TCP nudge once. Wake on LAN was set back to Off afterwards (`session.conf` byte for byte as before the test).

### State left on the tablet

Full mode on root_b on `v6.12.49-omk4` (`slot_kernel=omarkable`, fitImage `b2d950ec09cb...`), awake on the desktop, Wake on LAN Off, the owner's settings as before the test; the omk3 files kept in `/var/lib/omarkable/kernel/v6.12.49-omk3` with `kernel-pin.env.omk3` (the way back: section 8.4's last line), and a copy of them staged on the reMarkable side in `/home/root/omarkable/full/kernel/v6.12.49-omk3` for `install-full.sh kernel set omarkable` from there; the test's scripts and logs in `/var/lib/omarkable/kernel/omk4-test`.

## 9. Bluetooth recovery (patch 0008, draft `v6.12.49-omk5`)

The fault: omarkable docs/hardware.md section 7, "Bluetooth controller wedged after an off and on", and
docs/bluetooth.md, "A controller that stops answering". The test, in full mode on `root_b`:

1. Artifacts from docs/build-log.md build 6 into `/var/lib/omarkable/kernel/v6.12.49-omk5/`,
   `sha256sum -c --ignore-missing SHA256SUMS`; the slot's pin by hand as in section 8 (the old one kept as
   `/usr/lib/omarkable/full/kernel-pin.env.omk4`), then `omarkable-kernel set omarkable`, its plan id and
   `KERNEL root_b`.
2. The induced fault: from a raw HCI socket as root, `0xfc09` 115200 with its 4-byte parameter (the driver
   moves both sides), then `0xfc09` 3000000 with a 5-byte parameter (the driver passes it through: only
   the controller moves); then `omarchy-bluetooth-power off` and `on` as the session user, twice.
3. 20 off and on cycles with `omarchy-bluetooth-power`, each after a 4 s scan and a 3 s pause; one deep
   suspend (`omarkable-display sleep 60`, the agents' hold released for it), then a scan and one more cycle.

### Results 2026-12-27

| Step | omk4 | omk5 |
| --- | --- | --- |
| Off and on, healthy controller | 14 of 14 Powered (1.5 to 1.7 s) | 20 of 20 Powered (1.7 to 1.8 s), scans 12 to 52 new devices |
| Induced 3000000-baud controller | every power on failed (`FW already running`, `Opcode 0x0c03 failed: -110`) until the chip was powered off (the 4-byte command plus a stray byte) | recovered at the next power on: `Controller answered at 3000000 baud, not at 115200`; both cycles Powered |
| Command timeout | nothing (the driver's reset is never called) | `Command timeout, resetting the controller` |
| After a deep suspend (59.3 s, RTC) | (2026-12-26, docs/bluetooth.md) | Powered, scan lists devices, one more cycle Powered |

- The first omk5 build (wip/btpower dc3811f) failed the induced case with `Controller answers at neither
  115200 nor 3000000 baud`: the 3000000 attempt was answered, but the earlier timed-out command had left
  `HCI_CMD_PENDING` set, so the core dropped the answer. Build 2 (7381f2a) clears the flag before each attempt.
- In-band reset on this chip: `0xfcfc` from userspace on omk4 reset the controller (`ChipID: 7601`,
  firmware downloaded) and the adapter came back Powered.
- `IND_RST_BT` (unbind, 5 s, bind) did not reset a hung Bluetooth core; unbinding `btnxpuart` and the SDIO
  host `30b50000.mmc` (`WIFI_3V3` then `disabled`) and binding both again brought back Bluetooth and Wi-Fi.

### State left on the tablet

Draft omk5 build 2 (`slot_kernel_tag=v6.12.49-omk5`, `slot_kernel_check=ok`), the slot's pin naming it
(the omk4 pin kept as `kernel-pin.env.omk4`), Bluetooth on, Wake on LAN on, the agents' hold armed. Back
to omk4: the omk4 pin and artifacts, then `omarkable-kernel set omarkable` (plan, then `--execute`).

## 10. FUSE (`CONFIG_FUSE_FS=m`, release `v6.12.49-omk6`)

Why: xdg-document-portal mounts `/run/user/<uid>/doc` through FUSE and exits at start without `/dev/fuse` (omarkable `docs/app-integration.md`). The test, in full mode on `root_b`, from omk5:

1. Baseline on omk5: no `/dev/fuse`; `modprobe fuse` not found; the portal by hand (`/usr/lib/xdg-document-portal --replace` as the session user) fails.
2. Artifacts from docs/build-log.md build 7 into `/var/lib/omarkable/kernel/v6.12.49-omk6/`, `sha256sum -c --ignore-missing SHA256SUMS`; omk5's into `/var/lib/omarkable/kernel/v6.12.49-omk5/` for the way back; the slot's pin by hand (product branch `wip/omk6`'s `full/kernel-pin.env`, the old one kept as `kernel-pin.env.omk5`); `omarkable-kernel set omarkable`, its plan id and `KERNEL root_b`, from a transient unit.
3. After the start: `uname -r`, the counter, the acknowledgement; `ls -l /dev/fuse` (10, 229), `modprobe fuse`, `grep fuse /proc/filesystems`.
4. The portal by hand again: `findmnt /run/user/1000/doc`, `GetMountPoint`, and one document through `org.freedesktop.portal.Documents.Add` (the call a sandboxed app's file chooser result goes through), read back through the mount, then `Delete`; stop the portal and check the mount is gone.
5. Regression: Wi-Fi, Bluetooth on and off, USB network, panel, input devices, one deep suspend woken by a magic packet (an RTC alarm armed first), one timed restart from the desktop, kernel warnings against omk5's start, the owner's files.

Back to omk5: `cp -p /usr/lib/omarkable/full/kernel-pin.env.omk5 /usr/lib/omarkable/full/kernel-pin.env`, then `omarkable-kernel set omarkable` (plan, then `--execute`) with the files in `/var/lib/omarkable/kernel/v6.12.49-omk5`.

### Results 2026-12-29, the GCC-16 build (the release)

Full mode v1.0.833 on omk5 before the test; the USB cable to a MacBook, the magic packet from a Mac mini on the same Wi-Fi. Times EST.

| Check | omk5 (baseline) | omk6 |
| --- | --- | --- |
| `/dev/fuse` | missing | `crw-rw-rw- 10, 229`, made at start |
| `modprobe fuse` | `Module fuse not found` | loads (`fuse 131072`); `nodev fuse` in `/proc/filesystems`; `/sys/fs/fuse/connections` mounted |
| Portal by hand | `fuse: device /dev/fuse not found`, `fuse init failed: Can't mount path /run/user/1000/doc` | `fuse.portal` on `/run/user/1000/doc`; `GetMountPoint` answers; `Add` gave a document id, the file read back through `/run/user/1000/doc/<id>/<name>`, `Info` named the original path, `Delete` removed it; the mount went away with the portal |
| `systemd-analyze` | 313 ms + 13.163 s | 317 ms + 13.525 s (first start), 316 ms + 13.079 s (second) |

- **Switch:** the plan armed `rootb_errcnt=2` first (read back as 2 before the restart); executed 04:30:59; the USB link went down at 14 s, SSH answered 32.2 s after the execute, `boot-ok: root_b acknowledged` at 04:31:30: the first attempt; the counter back at 0, `slot_kernel_tag=v6.12.49-omk6`, `slot_kernel_check=ok`; the kernel log names GCC 16.1.1. `systemctl is-system-running`: running, no failed units.
- **Wi-Fi** connected (-55 dBm), the gateway answered 2 of 2. **Bluetooth** (off before): `omarchy-bluetooth-power on`, Powered, a 6 s scan listed devices, `off` again. **USB network:** `usb1` up, the UDC `configured`, SSH over the cable throughout. **Panel:** `panel-ready` at every start, the bridge counting updates and LCDIF frames. **Input:** the Type Folio, the Elan touch screen and pen, the power key and the Hall sensors enabled in sway; the PIN typed through a virtual uinput keyboard unlocked the lock screen three times; pen and touch were not exercised by a person or by injected events.
- **Deep suspend and Wake on LAN:** `omarkable-display sleep 240` as the session user (an RTC alarm 300 s out); suspend entry at 04:40:35 exited at once and the helper's retry entered at 04:40:38.9; the magic packet woke it at 04:41:06 (`hs_wakeup_reason = MAGIC PATTERN`, `pm_wakeup_irq` 200, the SDIO Wi-Fi card); SSH over Wi-Fi answered at once, over the cable 4.1 s after the packet. A first try earlier refused to sleep because an agent's SSH call re-armed its own wake lock ("a wake lock appeared, not suspending"), not a kernel effect.
- **Restart** from the desktop (the product lane's timing script, one run): restart to the lock screen 24.25 s (v1.0.6's median: 24.8 s), to SSH 18.53 s, the kernel starting at 8.03 s, `omarkable-boot-ok` done at 13.38 s of kernel time, unlocked after.
- **Kernel warnings** (`journalctl -k -p warning`, numbers masked) of the first omk6 start against omk5's start before it: 11 lines each; new on omk6 `iw61x: CMD_RESP: 0xcf block in pre_asleep!` twice at 15.8 s (in none of the 7 starts in the journal before it; not in the second omk6 start; Wi-Fi worked). Gone: the `watchdog did not stop!` line of omk5's shutdown.
- **The owner's files:** the 123 non-hidden files under `/home/omk`, sha256 of their sha256 list identical before and after.

Pass. Not covered: the portal as a running user service (the product still masks `xdg-document-portal.service` for users; dropping that mask on kernels with FUSE is the product's follow-up), a plain FUSE mount with sshfs or a fuse3 example, `initramfs/mutants.sh` with the new toolchain.

### Results 2026-12-29, the GCC-13 build (the tested alternative)

The same steps from the GCC-16 build, with docs/build-log.md build 7's tested alternative in `/var/lib/omarkable/kernel/v6.12.49-omk6-gcc13/` (`sha256sum -c` OK) and a hand-written slot pin naming that tag (the GCC-16 pin kept as `kernel-pin.env.omk6`, omk5's as `kernel-pin.env.omk5`).

| Check | GCC-13 build |
| --- | --- |
| Switch | plan armed `rootb_errcnt=2` (read back 2 at +4.4 s, before the restart); `boot-ok: root_b acknowledged` 05:18:45 at the first attempt, SSH back 30.9 s after the execute, counter 0, `slot_kernel_check=ok`; `uname` names GCC 13.3.0 and ld 2.42 |
| FUSE | `fuse` loaded at start by `modprobe@fuse` (`fuse 126976`; GCC-16: 131072), `nodev fuse`, `fusectl` mounted, `/dev/fuse` `crw-rw-rw- 10, 229` |
| Portal by hand | `fuse.portal` on `/run/user/1000/doc`, `GetMountPoint`, `Add`, read back through the mount, `Info`, `Delete`; the mount gone after the portal stops |
| `systemd-analyze` | 332 ms + 12.907 s, 322 ms + 12.747 s, 323 ms + 13.127 s (omk5 313 ms + 13.163 s) |

- **Wi-Fi** -55 dBm, the gateway 2 of 2 at every start; **Bluetooth** on, a 7 s scan listed 64 devices, off again; **USB network** up throughout; **panel and input** as for the GCC-16 build.
- **Deep suspend and Wake on LAN:** two entries refused by the g2194 regulator ("vpdd timer running") and retried by the helper, as on the GCC-16 build; deep suspend 05:23:36, the magic packet at 05:24:23 woke it at 05:24:24.66 (`hs_wakeup_reason = MAGIC PATTERN`, `pm_wakeup_irq` 200); SSH over Wi-Fi at once, over the cable 5 s after the packet.
- **Restart** from the desktop (the product's timing script): 24.8 s to the lock screen, SSH 20.33 s, the kernel at 7.86 s, `omarkable-boot-ok` at 13.44 s.
- **Kernel warnings** against omk5's start: the same 10 lines; only the per-boot iw61x `he_cap` value differs (and omk5's shutdown `watchdog did not stop!`); no new line in 3 starts.
- **The owner's files:** 123, the hash of their hashes identical before and after.

Pass: the same result as the GCC-16 build with omk5's kernel bytes. For a few hours it was the release candidate; the release is the GCC-16 build (the newer compiler), and this build stays the tested alternative.

### State left on the tablet

The GCC-13 build (`slot_kernel_tag=v6.12.49-omk6-gcc13`, `slot_kernel_check=ok`). Later the same day the slot's hand-written pin was replaced by omarkable's own `full/kernel-pin.env` (main 13cf54a, through `device/omk-sync.sh`): the same sums and commit, the tag named `v6.12.49-omk6` as the release will be; the kernel files on the tablet unchanged (410 files under `/boot`, `/usr/lib/modules` and `/var/lib/omarkable/kernel`, the same hash of hashes before and after), `kernel status` still `slot_kernel_check=ok`. The GCC-16 files stay in `/var/lib/omarkable/kernel/v6.12.49-omk6`, omk5's in `.../v6.12.49-omk5`; Bluetooth off as before, Wake on LAN on, unlocked at the desktop, no agent hold.

Then omarkable's pin moved to the GCC-16 build, the release, and the tablet is to move to the published `v6.12.49-omk6` with omarkable's own kernel update.

## 11. Wake filters by name (`patches/0009`, `v6.12.49-omk7`)

Why: reMarkable's driver let any TCP frame wake the sleeping tablet; the Signal client's server closing its idle connection woke it every 1 to 2.5 minutes. The test, in full mode on `root_b` from omk6: the release set from docs/build-log.md build 8 into `/var/lib/omarkable/kernel/v6.12.49-omk7/` (`sha256sum -c` OK), the product's pin naming omk7 synced with omarkable's dev loop, then `omarkable-kernel set omarkable`, its plan id and `KERNEL root_b`, from a transient unit. After the start: `/sys/module/iw61x_mlan/parameters/omk_wake_filters` reads `magic`; sleep with Wake on LAN on and the Signal client running: no wake for 10 minutes; one magic packet from another computer wakes it; with `magic,tcp-any` an SSH attempt wakes it again.

Results 2026-12-29 (the plan armed `rootb_errcnt=2`; executed 23:35:53 EST, SSH back after 30 s, `boot-ok: root_b acknowledged` 23:36:27 at the first attempt, counter 0, `slot_kernel_tag=v6.12.49-omk7`, `slot_kernel_check=ok`, `/proc/version` names GCC 16.1.1; Wi-Fi connected, Bluetooth off as found, `/dev/fuse` present).

## 12. The charger limit through a sleep (`patches/0010`, `v6.12.49-omk8`)

Why: with the USB gadget bound, a system suspend on a charger left the max77963 input limit (`current_max` of `max77963-charger`, the live CHGIN_ILIM register) at fusb303b's safe current, 50 mA, for the whole sleep. The test, in full mode on `root_b` from omk7, on a wall charger (battery under 85 %, front light 0, an agent wake lock held while measuring, reached over Wi-Fi because the USB link drops at the sleep):

1. Before, on omk7, the kernel log as the reading (1 s into a 2 s sleep cannot be read): `echo 1 > /sys/power/pm_print_times`, `dmesg -C`, an RTC alarm 2 s out, `echo mem > /sys/power/state`, then `current_max` every 0.05 s for 2 s and `dmesg | grep -E 'PM: suspend (entry|exit)|non-boot|fusb303b|ci_hdrc'`. Expected on omk7: `fusb303b ... Adjusting USB current to 50mA` before `Disabling non-boot CPUs`; the `pm_print_times` lines show which of fusb303b and `ci_hdrc.0` suspends first. Also note the charger class once (`dmesg | grep -E 'dedicated power supply|fusb303b'`; `udevadm monitor --kernel --property` during a replug: `USB_CHARGER_TYPE`): on a charger whose D+/D- are open ("dedicated power supply") the disconnect notifies nothing and neither the bug nor the fix shows.
2. The release set from docs/build-log.md build 9 into `/var/lib/omarkable/kernel/v6.12.49-omk8/` (`sha256sum -c` OK), omk7's kept in `.../v6.12.49-omk7`; the slot's pin by hand (the omk8 pin, the old one kept as `kernel-pin.env.omk7`); `omarkable-kernel set omarkable`, its plan id and `KERNEL root_b`, from a transient unit.
3. After the start: `uname -r`, the counter, the acknowledgement, `modinfo -F srcversion fusb303b` against omk7's; then step 1 again. Expected on omk8: no `Adjusting USB current to 50mA` line before `Disabling non-boot CPUs`, `current_max` 3075000 from the first sample on, one 50 mA dip of about one second after the thaw (the controller's second VBUS session) and none before it.
4. The long sleep: 20 minutes on an RTC wake with the charge counter before and after (omarkable's chargesleep runbook): several hundred mAh into the pack instead of about 6.6 mAh.
5. Regression: unplugged sleep (the limit after the wake 50 mA, as before), a computer's USB-A port (500 mA awake, 50 mA asleep as before, 500 mA again after the wake, SSH over USB back), the USB network, Wi-Fi, a magic-packet wake, kernel warnings against omk7's start.

Back to omk7: `cp -p /usr/lib/omarkable/full/kernel-pin.env.omk7 /usr/lib/omarkable/full/kernel-pin.env`, then `omarkable-kernel set omarkable` (plan, then `--execute`) with the files in `/var/lib/omarkable/kernel/v6.12.49-omk7`. A start that fails falls back to the reMarkable OS by the armed counter.

## 13. Buck only on a charger (`patches/0011`, `v6.12.49-omk8`)

Why: a charge limit (omarkable's Battery care, Limit 80 or 90 %) could only stop charging with `charger_mode` Off, which also turns the IC's DC-DC off, so the battery ran the tablet on the charger and cycled about 5 points an hour awake. With the patch, `charge_behaviour` `inhibit-charge` (MODE 0x4) keeps the DC-DC on: the charger runs the tablet and the battery current is about 0. The test, in full mode on `root_b` with omk8 (section 12 step 2 installs it), on a wall charger, battery under 95 %:

1. `cat /sys/class/power_supply/max77963-charger/charge_behaviour`: `[auto] inhibit-charge force-discharge`.
2. As root, `echo inhibit-charge > .../charge_behaviour`; read it back (`auto [inhibit-charge] force-discharge`); `charger_mode` reads `No data available`; `online` 1; the gauge's `current_now` about 0 (a few mA either way) over a minute, the charger's `current_now` (ICHGIN) about the tablet's draw. Then `echo auto > .../charge_behaviour`: charging again.
3. Unplug while held: no reset (`uptime` continues, no `SYSUVLO` or brown-out line in `dmesg`), the battery runs the tablet; replug: `charge_behaviour` reads `[auto]` (fusb303b wrote Charger at the detach).
4. With the product's Battery care on Limit 80 % above 80 %: the hold uses `inhibit-charge` (journal of `omarkable-marker`), the gauge current about 0 for 10 minutes instead of about -300 mA.
5. A USB accessory in host role (OTG): `charger_mode` reads `OTG Supply`, `echo inhibit-charge > .../charge_behaviour` fails with `Device or resource busy` and the accessory keeps its power.

Back to omk7 as in section 12.

Results 2026-12-31 (sections 12 and 13): step 2 of section 12 done on the owner's tablet (staged, `sha256sum -c` OK, the plan armed `rootb_errcnt=2`, `boot-ok: root_b acknowledged` at the first attempt, counter 0, `slot_kernel_tag=v6.12.49-omk8`, module hashes as built); section 13 step 1 reads `[auto] inhibit-charge force-discharge`. No charger was connected: the charger steps (section 12 steps 1, 3 to 5; section 13 steps 2 to 5) are still to run.

