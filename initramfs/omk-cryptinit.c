// SPDX-License-Identifier: MIT
/*
 * omk-cryptinit: the early unlock of an encrypted full-mode system slot (omarkable
 * docs/encryption-system.md). The /init of the initramfs that omarkable-kernel's build.sh links into
 * the image (config/omarkable.config); the same static file ships beside the fitImage as a tool.
 *
 * As /init of the initramfs built into omarkable's kernel (PID 1):
 *   - mounts devtmpfs, proc and sysfs, waits for root= from the kernel command line
 *   - mounts root= read-only. A plain slot (it has /sbin/init) is started as before.
 *   - an encrypted slot starts with a small plain boot area (U-Boot reads /boot/fitImage there) that
 *     holds omarkable/crypt.env: the cipher, where the encrypted area starts, and the CAAM blob of
 *     the volume key. The blob is loaded as a kernel "trusted" key (trusted.source=caam, already on
 *     reMarkable's command line): only this chip's CAAM can unseal it and the key never reaches
 *     userspace, exactly how reMarkable opens its own data partition with homekey.
 *   - dm-crypt maps the encrypted area with that key (omk-root), dm-linear maps the boot area
 *     (omk-boot, so full mode can mount it at /boot while dm-crypt holds the partition), the key is
 *     revoked from the keyring (dm-crypt keeps its copy), the ext4 inside must carry the UUID that
 *     crypt.env names (a wrong key gives garbage, never a valid superblock), then switch_root.
 *   - any failure: a line on the console and in the kernel log, then a reboot, which the boot
 *     loader counts as a failed start (the armed single attempt then falls back to the reMarkable).
 *
 * As a tool (not PID 1), for the installer and for tests on a scratch device:
 *   omk-cryptinit new-key DESC BYTES        seal a new random key in the CAAM; prints the blob (hex)
 *   omk-cryptinit open NAME DEV OFFSET SECTORS SECTOR_SIZE CIPHER BYTES BLOBFILE [ro]
 *                                           load the blob and map DEV with dm-crypt as NAME
 *   omk-cryptinit linear NAME DEV OFFSET SECTORS [ro]
 *   omk-cryptinit remove NAME
 *   omk-cryptinit fs-uuid DEV               the ext4 UUID of DEV (the check /init makes)
 * OFFSET and SECTORS count 512-byte units, as dmsetup does.
 *
 * No library beyond libc: add_key/keyctl and the device-mapper ioctls directly, so the initramfs is
 * this one static file (no busybox, no keyutils, no libdevmapper, no reMarkable binary).
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>
#include <linux/dm-ioctl.h>
#include <linux/keyctl.h>

#define ENV_REL "omarkable/crypt.env"
/* OMK_TEST (initramfs/test-init-host.sh only, never in a release; build.sh refuses a binary that
 * carries it): the command line comes from a
 * file, root may be a loop device, the "blob" is a raw key loaded as a "user" key (a build host has
 * no CAAM), and a failure exits instead of rebooting. */
#ifdef OMK_TEST
#define CMDLINE_PATH "/omk-test-cmdline"
#define KEY_TYPE "user"
#define ROOT_PREFIX "/dev/loop"
#else
#define CMDLINE_PATH "/proc/cmdline"
#define KEY_TYPE "trusted"
#define ROOT_PREFIX "/dev/mmcblk"
#endif
#define NEWROOT "/newroot"
#define BOOTAREA "/bootarea"

static int as_init;

static void say(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n >= (int)sizeof(buf))
		n = sizeof(buf) - 1;
	fprintf(stderr, "omk-cryptinit: %s\n", buf);
	if (as_init) {
		int k = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
		if (k >= 0) {
			dprintf(k, "<3>omk-cryptinit: %s\n", buf);
			close(k);
		}
	}
}

/* ------------------------------------------------------------------ keys */

static long k_add(const char *type, const char *desc, const void *pl, size_t n, int32_t ring)
{
	return syscall(SYS_add_key, type, desc, pl, n, ring);
}

static long k_ctl(int cmd, unsigned long a, unsigned long b, unsigned long c, unsigned long d)
{
	return syscall(SYS_keyctl, cmd, a, b, c, d);
}

/* A session keyring of our own: dm-crypt finds the key there by name (request_key searches the
 * caller's keyrings), and nothing else on the system sees it. */
static int own_session(void)
{
	if (k_ctl(KEYCTL_JOIN_SESSION_KEYRING, (unsigned long)"omk-cryptinit", 0, 0, 0) < 0) {
		say("cannot join a session keyring: %s", strerror(errno));
		return -1;
	}
	return 0;
}

static long trusted_load(const char *desc, const char *blobhex)
{
	size_t n = strlen(blobhex) + 6;
	char *pl = malloc(n);
	long id;
	if (!pl)
		return -1;
#ifdef OMK_TEST
	n = strlen(blobhex) / 2;
	for (size_t i = 0; i < n; i++)
		sscanf(blobhex + 2 * i, "%2hhx", (unsigned char *)pl + i);
	id = k_add(KEY_TYPE, desc, pl, n, KEY_SPEC_SESSION_KEYRING);
#else
	snprintf(pl, n, "load %s", blobhex);
	id = k_add(KEY_TYPE, desc, pl, strlen(pl), KEY_SPEC_SESSION_KEYRING);
#endif
	memset(pl, 0, n);
	free(pl);
	if (id < 0)
		say("the CAAM did not unseal the key (%s): not this chip's blob, or damaged", strerror(errno));
	return id;
}

static void key_drop(long id)
{
	if (id <= 0)
		return;
	k_ctl(KEYCTL_REVOKE, id, 0, 0, 0);
	k_ctl(KEYCTL_UNLINK, id, (unsigned long)KEY_SPEC_SESSION_KEYRING, 0, 0);
}

/* ------------------------------------------------------------------ device mapper */

static int dm_fd(void)
{
	int fd = open("/dev/mapper/control", O_RDWR | O_CLOEXEC);
	if (fd < 0 && errno == ENOENT) {
		mkdir("/dev/mapper", 0755);
		/* misc major 10, device-mapper minor 236 */
		if (mknod("/dev/mapper/control", S_IFCHR | 0600, makedev(10, 236)) == 0 || errno == EEXIST)
			fd = open("/dev/mapper/control", O_RDWR | O_CLOEXEC);
	}
	if (fd < 0)
		say("cannot open /dev/mapper/control: %s", strerror(errno));
	return fd;
}

static void dm_init_hdr(struct dm_ioctl *io, size_t size, const char *name)
{
	memset(io, 0, size);
	io->version[0] = DM_VERSION_MAJOR;
	io->version[1] = 0;
	io->version[2] = 0;
	io->data_size = size;
	io->data_start = sizeof(*io);
	snprintf(io->name, sizeof(io->name), "%s", name);
}

static int dm_simple(int fd, unsigned long req, const char *name, const char *uuid, uint32_t flags, uint64_t *dev)
{
	union {
		struct dm_ioctl io;
		char raw[16384];
	} b;
	dm_init_hdr(&b.io, sizeof(b), name);
	if (uuid)
		snprintf(b.io.uuid, sizeof(b.io.uuid), "%s", uuid);
	b.io.flags = flags;
	if (ioctl(fd, req, &b.io) < 0)
		return -1;
	if (dev)
		*dev = b.io.dev;
	return 0;
}

static int dm_load(int fd, const char *name, uint64_t start, uint64_t len, const char *type, const char *params, int ro)
{
	size_t plen = strlen(params) + 1;
	size_t spec = sizeof(struct dm_target_spec) + ((plen + 7) & ~(size_t)7);
	size_t size = sizeof(struct dm_ioctl) + spec;
	char *raw = calloc(1, size);
	struct dm_ioctl *io = (struct dm_ioctl *)raw;
	struct dm_target_spec *t;
	int rc;
	if (!raw)
		return -1;
	dm_init_hdr(io, size, name);
	io->target_count = 1;
	if (ro)
		io->flags |= DM_READONLY_FLAG;
	t = (struct dm_target_spec *)(raw + sizeof(*io));
	t->sector_start = start;
	t->length = len;
	t->next = spec;
	snprintf(t->target_type, sizeof(t->target_type), "%s", type);
	memcpy((char *)(t + 1), params, plen);
	rc = ioctl(fd, DM_TABLE_LOAD, io);
	memset(raw, 0, size); /* the params name the key only by description, but keep nothing */
	free(raw);
	return rc;
}

/* dm reports the device number in the kernel's huge encoding */
static dev_t dm_devt(uint64_t d)
{
	unsigned maj = (d >> 8) & 0xfff;
	unsigned min = (d & 0xff) | ((d >> 12) & 0xfff00);
	return makedev(maj, min);
}

/* Create NAME with one target and activate it; on success put a node at /dev/NAME. */
static int dm_create(const char *name, const char *uuid, uint64_t len, const char *type, const char *params, int ro, char *node, size_t nodesz)
{
	int fd = dm_fd();
	uint64_t dev = 0;
	if (fd < 0)
		return -1;
	if (dm_simple(fd, DM_DEV_CREATE, name, uuid, 0, &dev) < 0) {
		say("dm create %s: %s", name, strerror(errno));
		close(fd);
		return -1;
	}
	if (dm_load(fd, name, 0, len, type, params, ro) < 0) {
		say("dm table %s (%s): %s", name, type, strerror(errno));
		goto undo;
	}
	if (dm_simple(fd, DM_DEV_SUSPEND, name, NULL, 0, &dev) < 0) { /* no suspend flag: resume */
		say("dm resume %s: %s", name, strerror(errno));
		goto undo;
	}
	close(fd);
	if (node) {
		snprintf(node, nodesz, "/dev/%s", name);
		unlink(node);
		if (mknod(node, S_IFBLK | 0600, dm_devt(dev)) < 0) {
			say("mknod %s: %s", node, strerror(errno));
			return -1;
		}
	}
	return 0;
undo:
	dm_simple(fd, DM_DEV_REMOVE, name, NULL, 0, NULL);
	close(fd);
	return -1;
}

static int dm_remove(const char *name)
{
	int fd = dm_fd(), rc;
	char node[300];
	if (fd < 0)
		return -1;
	rc = dm_simple(fd, DM_DEV_REMOVE, name, NULL, 0, NULL);
	if (rc < 0)
		say("dm remove %s: %s", name, strerror(errno));
	close(fd);
	snprintf(node, sizeof(node), "/dev/%s", name);
	unlink(node);
	return rc;
}

/* ------------------------------------------------------------------ small helpers */

static int read_file(const char *path, char *buf, size_t sz)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n, t = 0;
	if (fd < 0)
		return -1;
	while (t < (ssize_t)sz - 1 && (n = read(fd, buf + t, sz - 1 - t)) > 0)
		t += n;
	close(fd);
	buf[t] = 0;
	return (int)t;
}

static int is_hex(const char *s)
{
	if (!*s)
		return 0;
	for (; *s; s++)
		if (!isxdigit((unsigned char)*s))
			return 0;
	return 1;
}

static int is_uint(const char *s)
{
	if (!*s)
		return 0;
	for (; *s; s++)
		if (*s < '0' || *s > '9')
			return 0;
	return 1;
}

/* the 16-byte ext4 UUID of DEV as 8-4-4-4-12 text, or -1 when DEV holds no ext4 superblock */
static int ext4_uuid(const char *dev, char *out, size_t sz)
{
	unsigned char sb[1024];
	int fd = open(dev, O_RDONLY | O_CLOEXEC);
	const unsigned char *u = sb + 0x68;
	ssize_t n;
	if (fd < 0)
		return -1;
	n = pread(fd, sb, sizeof(sb), 1024);
	close(fd);
	if (n != (ssize_t)sizeof(sb) || sb[0x38] != 0x53 || sb[0x39] != 0xef)
		return -1;
	snprintf(out, sz, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
		 u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
	return 0;
}

struct cryptenv {
	char cipher[64], blob[2048], fs_uuid[40], id[40];
	unsigned long long offset, sectors, sector_size, key_bytes;
	int version;
};

static int parse_env(const char *txt, struct cryptenv *e)
{
	const char *p = txt;
	memset(e, 0, sizeof(*e));
	while (*p) {
		const char *eol = strchr(p, '\n');
		size_t len = eol ? (size_t)(eol - p) : strlen(p);
		char line[2200], *v;
		if (len < sizeof(line) && *p != '#') {
			memcpy(line, p, len);
			line[len] = 0;
			v = strchr(line, '=');
			if (v) {
				*v++ = 0;
#define SETS(k, f) if (!strcmp(line, k)) snprintf(e->f, sizeof(e->f), "%s", v)
#define SETN(k, f) if (!strcmp(line, k) && is_uint(v)) e->f = strtoull(v, NULL, 10)
				SETS("OMK_CRYPT_CIPHER", cipher);
				SETS("OMK_CRYPT_BLOB", blob);
				SETS("OMK_CRYPT_FS_UUID", fs_uuid);
				SETS("OMK_CRYPT_ID", id);
				SETN("OMK_CRYPT_OFFSET", offset);
				SETN("OMK_CRYPT_SECTORS", sectors);
				SETN("OMK_CRYPT_SECTOR_SIZE", sector_size);
				SETN("OMK_CRYPT_KEY_BYTES", key_bytes);
				if (!strcmp(line, "OMK_CRYPT_VERSION") && is_uint(v))
					e->version = atoi(v);
			}
		}
		p = eol ? eol + 1 : p + len;
	}
	if (e->version != 1) { say("crypt.env: unknown version %d", e->version); return -1; }
	if (strcmp(e->cipher, "aes-xts-plain64") && strcmp(e->cipher, "capi:xts(aes)-plain64")) {
		say("crypt.env: cipher '%s' is not one this build accepts", e->cipher); return -1;
	}
	if (e->key_bytes != 32 && e->key_bytes != 64) { say("crypt.env: key size %llu", e->key_bytes); return -1; }
	if (e->sector_size != 512 && e->sector_size != 4096) { say("crypt.env: sector size %llu", e->sector_size); return -1; }
	if (!e->offset || !e->sectors || e->offset % 8 || e->sectors % 8) { say("crypt.env: offset/size"); return -1; }
	if (!is_hex(e->blob) || strlen(e->blob) % 2) { say("crypt.env: the blob is not hex"); return -1; }
	if (strlen(e->fs_uuid) != 36) { say("crypt.env: no filesystem UUID"); return -1; }
	if (!e->id[0]) snprintf(e->id, sizeof(e->id), "root");
	for (char *c = e->id; *c; c++)
		if (!isalnum((unsigned char)*c) && *c != '-') { say("crypt.env: bad id"); return -1; }
	return 0;
}

/* Map the encrypted area. Returns 0 and the node in NODE. */
static int open_crypt(const char *name, const char *dev, unsigned long long off, unsigned long long sectors,
		      unsigned long long ssz, const char *cipher, unsigned long long kbytes, const char *blobhex,
		      int ro, char *node, size_t nodesz)
{
	char desc[96], params[512], uuid[128];
	long id;
	int rc;
	snprintf(desc, sizeof(desc), "omk:%s", name);
	if (own_session() < 0)
		return -1;
	id = trusted_load(desc, blobhex);
	if (id < 0)
		return -1;
	if (ssz == 512)
		snprintf(params, sizeof(params), "%s :%llu:" KEY_TYPE ":%s 0 %s %llu", cipher, kbytes, desc, dev, off);
	else
		snprintf(params, sizeof(params), "%s :%llu:" KEY_TYPE ":%s 0 %s %llu 1 sector_size:%llu", cipher, kbytes, desc, dev, off, ssz);
	snprintf(uuid, sizeof(uuid), "OMK-CRYPT-%s", name);
	rc = dm_create(name, uuid, sectors, "crypt", params, ro, node, nodesz);
	key_drop(id); /* dm-crypt holds its own copy from here on */
	return rc;
}

static int open_linear(const char *name, const char *dev, unsigned long long off, unsigned long long sectors, int ro, char *node, size_t nodesz)
{
	char params[300], uuid[128];
	snprintf(params, sizeof(params), "%s %llu", dev, off);
	snprintf(uuid, sizeof(uuid), "OMK-LINEAR-%s", name);
	return dm_create(name, uuid, sectors, "linear", params, ro, node, nodesz);
}

/* ------------------------------------------------------------------ PID 1 */

static void fail_reboot(const char *why) __attribute__((noreturn));
static void fail_reboot(const char *why)
{
	say("cannot start this system: %s", why);
	say("restarting: the boot loader counts this start as failed and falls back to the reMarkable software");
	sync();
#ifdef OMK_TEST
	_exit(99);
#endif
	sleep(5);
	reboot(RB_AUTOBOOT);
	for (;;)
		pause();
}

static int cmdline_root(char *out, size_t sz, int *wait)
{
	char cl[4096], *tok, *save = NULL;
	*wait = 10;
	if (read_file(CMDLINE_PATH, cl, sizeof(cl)) < 0)
		return -1;
	out[0] = 0;
	for (tok = strtok_r(cl, " \n", &save); tok; tok = strtok_r(NULL, " \n", &save)) {
		if (!strncmp(tok, "root=", 5))
			snprintf(out, sz, "%s", tok + 5);
		else if (!strncmp(tok, "rootwait=", 9) && is_uint(tok + 9) && atoi(tok + 9) > *wait)
			*wait = atoi(tok + 9);
	}
	return out[0] && !strncmp(out, ROOT_PREFIX, strlen(ROOT_PREFIX)) ? 0 : -1;
}

static int wait_dev(const char *dev, int secs)
{
	struct stat st;
	for (int i = 0; i < secs * 10; i++) {
		if (stat(dev, &st) == 0 && S_ISBLK(st.st_mode))
			return 0;
		usleep(100000);
	}
	return -1;
}

static void switch_root(char **argv) __attribute__((noreturn));
static void switch_root(char **argv)
{
	struct stat st;
	if (stat(NEWROOT "/sbin/init", &st) < 0 && lstat(NEWROOT "/sbin/init", &st) < 0)
		fail_reboot("the system has no /sbin/init");
	umount2("/proc", MNT_DETACH);
	umount2("/sys", MNT_DETACH);
	if (mount("/dev", NEWROOT "/dev", NULL, MS_MOVE, NULL) < 0)
		umount2("/dev", MNT_DETACH);
	unlink("/init"); /* frees the initramfs copy; everything else here is an empty directory */
	if (chdir(NEWROOT) < 0 || mount(NEWROOT, "/", NULL, MS_MOVE, NULL) < 0 || chroot(".") < 0 || chdir("/") < 0)
		fail_reboot("switch_root failed");
	argv[0] = "/sbin/init";
	execv("/sbin/init", argv);
	fail_reboot("exec /sbin/init failed");
}

static int run_init(char **argv)
{
	char root[128], txt[4096], node[300], bnode[300], uuid[40];
	struct cryptenv e;
	struct timespec t0, t1;
	int wait;

	as_init = 1;
	mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, "mode=0755");
	mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL);
	mount("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL);
	clock_gettime(CLOCK_MONOTONIC, &t0);

	if (cmdline_root(root, sizeof(root), &wait) < 0)
		fail_reboot("no root=" ROOT_PREFIX "... on the kernel command line");
	if (wait_dev(root, wait) < 0)
		fail_reboot("the root partition did not appear");
	mkdir(NEWROOT, 0755);
	if (mount(root, NEWROOT, "ext4", MS_RDONLY, NULL) < 0)
		fail_reboot("the root partition holds no ext4 that mounts");

	/* plain slot: what the kernel would have done without an initramfs */
	if (read_file(NEWROOT "/" ENV_REL, txt, sizeof(txt)) < 0)
		switch_root(argv);

	if (parse_env(txt, &e) < 0)
		fail_reboot("omarkable/crypt.env in the boot area is not valid");
	umount2(NEWROOT, 0);
	if (open_linear("omk-boot", root, 0, e.offset, 1, bnode, sizeof(bnode)) < 0)
		fail_reboot("could not map the boot area");
	if (open_crypt("omk-root", root, e.offset, e.sectors, e.sector_size, e.cipher, e.key_bytes, e.blob, 0, node, sizeof(node)) < 0)
		fail_reboot("could not open the encrypted system");
	memset(e.blob, 0, sizeof(e.blob));
	if (ext4_uuid(node, uuid, sizeof(uuid)) < 0 || strcmp(uuid, e.fs_uuid)) {
		dm_remove("omk-root");
		fail_reboot("the unlocked area holds no ext4 with the recorded UUID (wrong key or damaged)");
	}
	if (mount(node, NEWROOT, "ext4", MS_RDONLY, NULL) < 0)
		fail_reboot("the unlocked system does not mount");
	clock_gettime(CLOCK_MONOTONIC, &t1);
	say("system unlocked by this chip in %ld ms", (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000));
	switch_root(argv);
}

/* ------------------------------------------------------------------ tool mode */

static int usage(void)
{
	fprintf(stderr, "usage: omk-cryptinit new-key DESC BYTES | open NAME DEV OFFSET SECTORS SECTOR_SIZE CIPHER BYTES BLOBFILE [ro]\n"
			"       | linear NAME DEV OFFSET SECTORS [ro] | remove NAME | fs-uuid DEV\n");
	return 2;
}

int main(int argc, char **argv)
{
	if (getpid() == 1)
		return run_init(argv);
	if (argc < 2)
		return usage();

	if (!strcmp(argv[1], "new-key") && argc == 4 && is_uint(argv[3])) {
		char pl[32], hex[4096];
		long id, n;
		if (own_session() < 0)
			return 1;
		snprintf(pl, sizeof(pl), "new %s", argv[3]);
		id = k_add("trusted", argv[2], pl, strlen(pl), KEY_SPEC_SESSION_KEYRING);
		if (id < 0) { say("trusted key not created: %s", strerror(errno)); return 1; }
		n = k_ctl(KEYCTL_READ, id, (unsigned long)hex, sizeof(hex) - 1, 0);
		key_drop(id);
		if (n <= 0 || n >= (long)sizeof(hex)) { say("cannot read the blob back"); return 1; }
		hex[n] = 0;
		printf("%s\n", hex);
		return 0;
	}
	if (!strcmp(argv[1], "open") && (argc == 10 || (argc == 11 && !strcmp(argv[10], "ro")))) {
		char blob[2048], node[300];
		int n = read_file(argv[9], blob, sizeof(blob));
		if (n <= 0) { say("cannot read %s", argv[9]); return 1; }
		while (n > 0 && (blob[n - 1] == '\n' || blob[n - 1] == ' '))
			blob[--n] = 0;
		if (!is_uint(argv[4]) || !is_uint(argv[5]) || !is_uint(argv[6]) || !is_uint(argv[8]) || !is_hex(blob))
			return usage();
		if (open_crypt(argv[2], argv[3], strtoull(argv[4], NULL, 10), strtoull(argv[5], NULL, 10), strtoull(argv[6], NULL, 10),
			       argv[7], strtoull(argv[8], NULL, 10), blob, argc == 11, node, sizeof(node)) < 0)
			return 1;
		printf("%s\n", node);
		return 0;
	}
	if (!strcmp(argv[1], "linear") && (argc == 6 || (argc == 7 && !strcmp(argv[6], "ro")))) {
		char node[300];
		if (!is_uint(argv[4]) || !is_uint(argv[5]))
			return usage();
		if (open_linear(argv[2], argv[3], strtoull(argv[4], NULL, 10), strtoull(argv[5], NULL, 10), argc == 7, node, sizeof(node)) < 0)
			return 1;
		printf("%s\n", node);
		return 0;
	}
	if (!strcmp(argv[1], "remove") && argc == 3)
		return dm_remove(argv[2]) < 0;
	if (!strcmp(argv[1], "fs-uuid") && argc == 3) {
		char u[40];
		if (ext4_uuid(argv[2], u, sizeof(u)) < 0) { say("%s holds no ext4 superblock", argv[2]); return 1; }
		printf("%s\n", u);
		return 0;
	}
	return usage();
}
