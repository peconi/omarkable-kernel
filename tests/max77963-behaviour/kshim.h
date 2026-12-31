/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Userspace stand-ins for the kernel interfaces
 * drivers/power/supply/max77963-charger.c uses, so the driver source can be
 * compiled into the host test in this directory without changes. The I2C
 * registers are a fake regmap (a 256-byte register file); mutexes record who
 * holds them so the test can see which register accesses are serialised;
 * power supplies keep their desc and drvdata so harness.c can model the
 * power_supply sysfs core of this kernel (drivers/power/supply/
 * power_supply_sysfs.c) on top of them.
 */
#ifndef KSHIM_H
#define KSHIM_H

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;

#define __packed __attribute__((packed))
#define __maybe_unused __attribute__((unused))
#define container_of(ptr, type, member) \
	((type *)((char *)(ptr) - offsetof(type, member)))
#define BIT(n) (1U << (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define WARN_ON(c) ({ int __c = !!(c); if (__c) sim_warn++; __c; })
#define fallthrough __attribute__((fallthrough))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define clamp(v, lo, hi) min(max(v, lo), hi)
#define clamp_val clamp
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define GFP_KERNEL 0
#define PAGE_SIZE 4096		/* a sysfs show buffer */
#define EPROBE_DEFER 517
#define ENOTSUPP 524
#define NOTIFY_DONE 0

extern int sim_verbose, sim_warn, sim_errs;
#define dev_info(d, ...) do { if (sim_verbose) printf("  [info] " __VA_ARGS__); } while (0)
#define dev_warn(d, ...) do { if (sim_verbose) printf("  [warn] " __VA_ARGS__); } while (0)
#define dev_err(d, ...) do { sim_errs++; if (sim_verbose) printf("  [err] " __VA_ARGS__); } while (0)
#define dev_dbg(d, ...) do { } while (0)
static inline int dev_err_probe(const void *d, int e, const char *fmt, ...) { return e; }

/* module */
#define MODULE_AUTHOR(x)
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_DEVICE_TABLE(t, n)
#define module_i2c_driver(d)

/* device, of, i2c, pm */
struct device_node { int dummy; };
struct kobject { int dummy; };
struct device {
	void *driver_data;
	struct device_node *of_node;
	struct kobject kobj;
};
struct attribute { const char *name; unsigned short mode; };
struct attribute_group { const char *name; struct attribute **attrs; };
struct device_attribute {
	struct attribute attr;
	ssize_t (*show)(struct device *, struct device_attribute *, char *);
	ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t);
};
#define DEVICE_ATTR_RW(_name) \
	struct device_attribute dev_attr_##_name = { { #_name, 0644 }, _name##_show, _name##_store }
static inline void *dev_get_drvdata(const struct device *d) { return d->driver_data; }
static inline int sysfs_create_group(struct kobject *k, const struct attribute_group *g) { return 0; }
static inline void sysfs_remove_group(struct kobject *k, const struct attribute_group *g) { }
static inline int sysfs_emit(char *buf, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, PAGE_SIZE, fmt, ap);
	va_end(ap);
	return n;
}
static inline int kstrtoint(const char *s, unsigned int base, int *res)
{
	char *e;
	long v = strtol(s, &e, base);

	if (e == s)
		return -EINVAL;
	*res = (int)v;
	return 0;
}
static inline int kstrtouint(const char *s, unsigned int base, unsigned int *res)
{
	int v, r = kstrtoint(s, base, &v);

	if (!r)
		*res = (unsigned int)v;
	return r;
}
struct of_device_id { const char *compatible; };
static inline bool of_property_read_bool(const struct device_node *n, const char *p) { return false; }
static inline int of_property_read_u32(const struct device_node *n, const char *p, u32 *v) { return -EINVAL; }
static inline int of_property_read_variable_u32_array(const struct device_node *n, const char *p,
						      u32 *v, size_t mn, size_t mx) { return -EINVAL; }
struct i2c_client { struct device dev; int irq; };
struct dev_pm_ops {
	int (*freeze)(struct device *);
	int (*restore)(struct device *);
	int (*suspend)(struct device *);
	int (*resume)(struct device *);
};
struct i2c_driver {
	struct { const char *name; const struct of_device_id *of_match_table;
		 const struct dev_pm_ops *pm; } driver;
	int (*probe)(struct i2c_client *);
	void (*remove)(struct i2c_client *);
	void (*shutdown)(struct i2c_client *);
};
static inline void *i2c_get_clientdata(const struct i2c_client *c) { return c->dev.driver_data; }
static inline void i2c_set_clientdata(struct i2c_client *c, void *d) { c->dev.driver_data = d; }
static inline void *devm_kzalloc(struct device *d, size_t n, int f) { return calloc(1, n); }
static inline void *devm_kcalloc(struct device *d, size_t n, size_t s, int f) { return calloc(n, s); }
static inline void device_set_wakeup_capable(struct device *d, bool c) { }
static inline int dev_pm_set_wake_irq(struct device *d, int irq) { return 0; }
static inline void dev_pm_clear_wake_irq(struct device *d) { }

/* reboot */
struct sys_off_data { void *cb_data; };
static inline int devm_register_power_off_handler(struct device *d, int (*cb)(struct sys_off_data *),
						  void *data) { return 0; }

/* gpio, irq */
struct gpio_desc { int value; };
#define GPIOD_IN 0
static inline struct gpio_desc *devm_gpiod_get_optional(struct device *d, const char *id, int f) { return NULL; }
static inline int gpiod_get_value_cansleep(const struct gpio_desc *g) { return g->value; }
static inline int gpiod_to_irq(const struct gpio_desc *g) { return 1; }
typedef int irqreturn_t;
#define IRQ_HANDLED 1
#define IRQF_ONESHOT 0
#define IRQF_TRIGGER_FALLING 0
#define IRQF_TRIGGER_RISING 0
#define IRQF_TRIGGER_LOW 0
static inline int devm_request_threaded_irq(struct device *d, int irq, void *h, void *t,
					    unsigned long f, const char *n, void *data) { return 0; }
static inline void enable_irq(int irq) { }
static inline void disable_irq(int irq) { }

/* time, completion */
static inline unsigned long msecs_to_jiffies(unsigned int m) { return m; }
static inline void msleep(unsigned int m) { }
struct completion { int done; };
static inline void init_completion(struct completion *c) { c->done = 0; }
static inline void reinit_completion(struct completion *c) { c->done = 0; }
static inline void complete(struct completion *c) { c->done = 1; }
static inline unsigned long wait_for_completion_timeout(struct completion *c, unsigned long t) { return 1; }

/* mutex: records the holder, so the test can see what a register access ran under */
struct mutex { int inited; int held; };
extern long sim_unlocks, sim_uninit;
extern struct mutex *sim_last_locked;
static inline void mutex_init(struct mutex *m) { m->inited = 1; m->held = 0; }
static inline void mutex_lock(struct mutex *m)
{
	if (!m->inited)
		sim_uninit++;
	m->held++;
	sim_last_locked = m;
}
static inline void mutex_unlock(struct mutex *m) { m->held--; sim_unlocks++; }

/* regmap: a register file with an access log */
struct regmap_config { int reg_bits; int val_bits; };
struct regmap { u8 reg[256]; };
struct reg_field { unsigned int reg, lsb, msb; };
#define REG_FIELD(_r, _l, _m) { .reg = (_r), .lsb = (_l), .msb = (_m) }
struct regmap_field { struct regmap *map; struct reg_field f; };
extern struct regmap sim_map;
void sim_reg_access(unsigned int reg, bool write, unsigned int val);
static inline struct regmap *devm_regmap_init_i2c(struct i2c_client *c, const struct regmap_config *cfg)
{
	return &sim_map;
}
static inline struct regmap_field *devm_regmap_field_alloc(struct device *d, struct regmap *m,
							   struct reg_field f)
{
	struct regmap_field *rf = calloc(1, sizeof(*rf));

	rf->map = m;
	rf->f = f;
	return rf;
}
static inline int regmap_read(struct regmap *m, unsigned int reg, unsigned int *val)
{
	sim_reg_access(reg, false, 0);
	*val = m->reg[reg & 0xff];
	return 0;
}
static inline int regmap_write(struct regmap *m, unsigned int reg, unsigned int val)
{
	m->reg[reg & 0xff] = (u8)val;
	sim_reg_access(reg, true, val);
	return 0;
}
static inline int regmap_update_bits(struct regmap *m, unsigned int reg, unsigned int mask,
				     unsigned int val)
{
	unsigned int v;

	regmap_read(m, reg, &v);
	return regmap_write(m, reg, (v & ~mask) | (val & mask));
}
#define FMASK(rf) ((((1U << ((rf)->f.msb - (rf)->f.lsb + 1)) - 1)) << (rf)->f.lsb)
static inline int regmap_field_read(struct regmap_field *rf, unsigned int *val)
{
	unsigned int v;

	regmap_read(rf->map, rf->f.reg, &v);
	*val = (v & FMASK(rf)) >> rf->f.lsb;
	return 0;
}
static inline int regmap_field_write(struct regmap_field *rf, unsigned int val)
{
	return regmap_update_bits(rf->map, rf->f.reg, FMASK(rf), val << rf->f.lsb);
}
#define regmap_read_poll_timeout(m, reg, v, cond, sl, to) \
	({ regmap_read(m, reg, &(v)); (cond) ? 0 : -ETIMEDOUT; })

/* thermal */
struct thermal_zone_device { void *devdata; };
struct thermal_zone_device_ops { int (*get_temp)(struct thermal_zone_device *, int *); };
struct thermal_cooling_device { void *devdata; };
struct thermal_cooling_device_ops {
	int (*get_max_state)(struct thermal_cooling_device *, unsigned long *);
	int (*get_cur_state)(struct thermal_cooling_device *, unsigned long *);
	int (*set_cur_state)(struct thermal_cooling_device *, unsigned long);
};
static inline void *thermal_zone_device_priv(struct thermal_zone_device *t) { return t->devdata; }
static inline struct thermal_zone_device *devm_thermal_of_zone_register(struct device *d, int id,
	void *data, const struct thermal_zone_device_ops *ops)
{
	struct thermal_zone_device *t = calloc(1, sizeof(*t));

	t->devdata = data;
	return t;
}
static inline struct thermal_cooling_device *devm_thermal_of_cooling_device_register(struct device *d,
	struct device_node *n, const char *t, void *data, const struct thermal_cooling_device_ops *ops)
{
	struct thermal_cooling_device *c = calloc(1, sizeof(*c));

	c->devdata = data;
	return c;
}

/* power supply: this kernel's include/linux/power_supply.h values */
enum { POWER_SUPPLY_STATUS_UNKNOWN = 0, POWER_SUPPLY_STATUS_CHARGING, POWER_SUPPLY_STATUS_DISCHARGING,
	POWER_SUPPLY_STATUS_NOT_CHARGING, POWER_SUPPLY_STATUS_FULL };
enum { POWER_SUPPLY_CHARGE_TYPE_UNKNOWN = 0, POWER_SUPPLY_CHARGE_TYPE_NONE,
	POWER_SUPPLY_CHARGE_TYPE_TRICKLE, POWER_SUPPLY_CHARGE_TYPE_FAST,
	POWER_SUPPLY_CHARGE_TYPE_STANDARD };
enum { POWER_SUPPLY_HEALTH_UNKNOWN = 0, POWER_SUPPLY_HEALTH_GOOD, POWER_SUPPLY_HEALTH_OVERVOLTAGE,
	POWER_SUPPLY_HEALTH_OVERCURRENT, POWER_SUPPLY_HEALTH_NO_BATTERY,
	POWER_SUPPLY_HEALTH_SAFETY_TIMER_EXPIRE };
enum { POWER_SUPPLY_MODE_CHARGER = 0, POWER_SUPPLY_MODE_OTG_SUPPLY, POWER_SUPPLY_MODE_ALL_OFF };
enum power_supply_charge_behaviour {
	POWER_SUPPLY_CHARGE_BEHAVIOUR_AUTO = 0,
	POWER_SUPPLY_CHARGE_BEHAVIOUR_INHIBIT_CHARGE,
	POWER_SUPPLY_CHARGE_BEHAVIOUR_FORCE_DISCHARGE,
};
enum power_supply_type { POWER_SUPPLY_TYPE_UNKNOWN = 0, POWER_SUPPLY_TYPE_BATTERY,
	POWER_SUPPLY_TYPE_USB = 4 };
enum power_supply_property {
	POWER_SUPPLY_PROP_STATUS = 0,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR,
	POWER_SUPPLY_PROP_CHARGER_MODE,
	SIM_NUM_PROPS,
};
union power_supply_propval { int intval; const char *strval; };
struct power_supply;
struct power_supply_desc {
	const char *name;
	enum power_supply_type type;
	u8 charge_behaviours;
	bool no_thermal;
	const enum power_supply_property *properties;
	size_t num_properties;
	int (*get_property)(struct power_supply *, enum power_supply_property,
			    union power_supply_propval *);
	int (*set_property)(struct power_supply *, enum power_supply_property,
			    const union power_supply_propval *);
	int (*property_is_writeable)(struct power_supply *, enum power_supply_property);
};
struct power_supply_config { void *drv_data; struct device_node *of_node; };
struct power_supply { const struct power_supply_desc *desc; void *drv_data; };
extern struct power_supply sim_psy[4];
extern int sim_npsy;
static inline struct power_supply *devm_power_supply_register(struct device *d,
	const struct power_supply_desc *desc, const struct power_supply_config *cfg)
{
	struct power_supply *p = &sim_psy[sim_npsy++];

	p->desc = desc;
	p->drv_data = cfg->drv_data;
	return p;
}
static inline void *power_supply_get_drvdata(struct power_supply *p) { return p->drv_data; }
static inline void power_supply_changed(struct power_supply *p) { }

#include <strings.h>

#endif
