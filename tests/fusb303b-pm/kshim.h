/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Userspace stand-ins for the kernel interfaces drivers/usb/typec/fusb303b.c
 * uses, so the driver source can be compiled into the host test in this
 * directory without changes. Work items, delayed work and the interrupt are
 * simulated on a virtual clock; the I2C registers are a fake regmap; the
 * charger's CHGIN limit is whatever the driver last set through
 * power_supply_set_property(CURRENT_MAX).
 */
#ifndef KSHIM_H
#define KSHIM_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
typedef uint32_t u32;

#define __maybe_unused __attribute__((unused))
#define container_of(ptr, type, member) \
	((type *)((char *)(ptr) - offsetof(type, member)))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define BIT(n) (1U << (n))
#define GENMASK(h, l) (((~0U) << (l)) & (~0U >> (31 - (h))))
#define FIELD_GET(m, v) (((v) & (m)) >> __builtin_ctz(m))
#define FIELD_PREP(m, v) (((v) << __builtin_ctz(m)) & (m))
#define MSEC_PER_SEC 1000
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define fallthrough __attribute__((fallthrough))

extern int sim_verbose;
#define dev_info(d, ...) do { if (sim_verbose) printf("  [info] " __VA_ARGS__); } while (0)
#define dev_warn(d, ...) do { if (sim_verbose) printf("  [warn] " __VA_ARGS__); } while (0)
#define dev_err(d, ...) do { if (sim_verbose) printf("  [err] " __VA_ARGS__); } while (0)
#define dev_err_once dev_err
#define dev_dbg(d, ...) do { } while (0)
#define EPROBE_DEFER 517

/* device, i2c */
struct device_node { int dummy; };
struct fwnode_handle { int dummy; };
struct device {
	void *driver_data;
	struct device_node *of_node;
	struct { int dummy; } kobj;
};
struct i2c_client {
	struct device dev;
	int irq;
};
static inline int dev_err_probe(const struct device *d, int e, const char *fmt, ...) { return e; }
#define to_i2c_client(d) container_of(d, struct i2c_client, dev)
static inline void *dev_get_drvdata(const struct device *dev) { return dev->driver_data; }
static inline void *i2c_get_clientdata(const struct i2c_client *c) { return c->dev.driver_data; }
static inline void i2c_set_clientdata(struct i2c_client *c, void *d) { c->dev.driver_data = d; }

/* spinlock: a held lock taken again is a bug the test must see */
typedef struct { int held; } spinlock_t;
static inline void spin_lock_init(spinlock_t *l) { l->held = 0; }
#define spin_lock_irqsave(l, f) do { (f) = 0; if ((l)->held) { fprintf(stderr, "deadlock: %s held\n", #l); abort(); } (l)->held = 1; } while (0)
#define spin_unlock_irqrestore(l, f) do { (void)(f); (l)->held = 0; } while (0)

/* work, delayed work: a virtual clock in milliseconds */
struct work_struct {
	void (*func)(struct work_struct *);
	int pending;
	long seq;
};
struct delayed_work {
	struct work_struct work;
	int timer_pending;
	long due_ms;
};
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
void sim_register_work(struct work_struct *w);
void sim_register_dwork(struct delayed_work *dw);
#define INIT_WORK(w, f) do { (w)->func = (f); (w)->pending = 0; sim_register_work(w); } while (0)
#define INIT_DELAYED_WORK(dw, f) do { (dw)->work.func = (f); (dw)->work.pending = 0; (dw)->timer_pending = 0; sim_register_dwork(dw); } while (0)
static inline unsigned long msecs_to_jiffies(unsigned int ms) { return ms; }
bool schedule_work(struct work_struct *w);
bool schedule_delayed_work(struct delayed_work *dw, unsigned long delay);
bool cancel_work_sync(struct work_struct *w);
bool cancel_delayed_work_sync(struct delayed_work *dw);
bool flush_work(struct work_struct *w);
bool flush_delayed_work(struct delayed_work *dw);

/* regmap */
struct regmap { unsigned int regs[256]; };
struct regmap_config { int reg_bits, val_bits; };
static inline int regmap_read(struct regmap *m, unsigned int r, unsigned int *v) { *v = m->regs[r & 0xff]; return 0; }
int regmap_write(struct regmap *m, unsigned int r, unsigned int v);
static inline int regmap_update_bits(struct regmap *m, unsigned int r, unsigned int mask, unsigned int v)
{
	m->regs[r & 0xff] = (m->regs[r & 0xff] & ~mask) | (v & mask);
	return 0;
}
static inline struct regmap *devm_regmap_init_i2c(struct i2c_client *c, const struct regmap_config *cfg) { return NULL; }

/* power supply */
enum power_supply_property {
	POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_CURRENT_MAX, POWER_SUPPLY_PROP_CHARGER_MODE,
};
enum { POWER_SUPPLY_HEALTH_GOOD, POWER_SUPPLY_HEALTH_NO_BATTERY };
enum { POWER_SUPPLY_MODE_CHARGER, POWER_SUPPLY_MODE_OTG_SUPPLY };
union power_supply_propval { int intval; const char *strval; };
struct power_supply { int dummy; };
int power_supply_get_property(struct power_supply *psy, enum power_supply_property p, union power_supply_propval *v);
int power_supply_set_property(struct power_supply *psy, enum power_supply_property p, const union power_supply_propval *v);
static inline struct power_supply *devm_power_supply_get_by_phandle(struct device *d, const char *n) { return NULL; }

/* gpio, irq, wakeup */
struct gpio_desc { int dummy; };
#define GPIOD_OUT_HIGH 1
static inline struct gpio_desc *devm_gpiod_get_optional(struct device *d, const char *n, int f) { return NULL; }
static inline void gpiod_set_value_cansleep(struct gpio_desc *g, int v) { }
typedef enum { IRQ_NONE, IRQ_HANDLED } irqreturn_t;
#define IRQF_ONESHOT 0
void disable_irq(int irq);
void enable_irq(int irq);
static inline int enable_irq_wake(int irq) { return 0; }
static inline int disable_irq_wake(int irq) { return 0; }
static inline int devm_request_threaded_irq(struct device *d, int irq, void *h, irqreturn_t (*t)(int, void *), int f, const char *n, void *data) { return 0; }
static inline bool device_may_wakeup(struct device *d) { return false; }
static inline int device_init_wakeup(struct device *d, bool e) { return 0; }
static inline void pm_wakeup_event(struct device *d, unsigned int ms) { }
static inline void msleep(unsigned int ms) { }
static inline const char *dev_name(const struct device *d) { return "fusb303b"; }

/* of, fwnode */
static inline int of_property_read_u32(struct device_node *n, const char *p, u32 *v) { return -EINVAL; }
static inline bool of_property_present(struct device_node *n, const char *p) { return false; }
static inline struct device_node *of_parse_phandle(struct device_node *n, const char *p, int i) { return NULL; }
static inline void of_node_put(struct device_node *n) { }
static inline struct fwnode_handle *device_get_named_child_node(struct device *d, const char *n) { return NULL; }
static inline void fwnode_handle_put(struct fwnode_handle *f) { }
static inline void *devm_kzalloc(struct device *d, size_t s, int f) { return calloc(1, s); }
#define GFP_KERNEL 0

/* sysfs */
struct attribute { const char *name; };
struct device_attribute {
	struct attribute attr;
	ssize_t (*store)(struct device *, struct device_attribute *, const char *, size_t);
};
#define DEVICE_ATTR_WO(n) struct device_attribute dev_attr_##n = { .attr = { .name = #n }, .store = n##_store }
struct attribute_group { struct attribute **attrs; };
static inline int sysfs_create_group(void *k, const struct attribute_group *g) { return 0; }
static inline void sysfs_remove_group(void *k, const struct attribute_group *g) { }

/* usb */
enum usb_device_state {
	USB_STATE_NOTATTACHED, USB_STATE_ATTACHED, USB_STATE_POWERED,
	USB_STATE_RECONNECTING, USB_STATE_UNAUTHENTICATED, USB_STATE_DEFAULT,
	USB_STATE_ADDRESS, USB_STATE_CONFIGURED, USB_STATE_SUSPENDED,
};
enum usb_charger_type { UNKNOWN_TYPE, SDP_TYPE, DCP_TYPE, CDP_TYPE, ACA_TYPE };
struct usb_gadget { enum usb_device_state state; };
struct usb_otg { struct usb_gadget *gadget; };
struct usb_phy { struct usb_otg *otg; enum usb_charger_type chg_type; };
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); };
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
static inline struct usb_phy *devm_usb_get_phy_by_node(struct device *d, struct device_node *n, struct notifier_block *nb) { return NULL; }
enum usb_role { USB_ROLE_NONE, USB_ROLE_HOST, USB_ROLE_DEVICE };
struct usb_role_switch { int dummy; };
static inline int usb_role_switch_set_role(struct usb_role_switch *s, enum usb_role r) { return 0; }
static inline struct usb_role_switch *fwnode_usb_role_switch_get(struct fwnode_handle *f) { return NULL; }
static inline void usb_role_switch_put(struct usb_role_switch *s) { }

/* typec */
enum typec_role { TYPEC_SINK, TYPEC_SOURCE };
#define TYPEC_NO_PREFERRED_ROLE (-1)
enum typec_data_role { TYPEC_DEVICE, TYPEC_HOST };
enum typec_port_type { TYPEC_PORT_SRC, TYPEC_PORT_SNK, TYPEC_PORT_DRP };
enum typec_port_data { TYPEC_PORT_DFP, TYPEC_PORT_UFP, TYPEC_PORT_DRD };
enum typec_pwr_opmode { TYPEC_PWR_MODE_USB, TYPEC_PWR_MODE_1_5A, TYPEC_PWR_MODE_3_0A, TYPEC_PWR_MODE_PD };
enum typec_accessory { TYPEC_ACCESSORY_NONE, TYPEC_ACCESSORY_AUDIO, TYPEC_ACCESSORY_DEBUG };
#define USB_TYPEC_REV_1_3 0x130
struct typec_port { void *drvdata; };
struct typec_partner { int dummy; };
struct typec_partner_desc { enum typec_accessory accessory; };
struct typec_operations {
	int (*try_role)(struct typec_port *, int);
	int (*dr_set)(struct typec_port *, enum typec_data_role);
	int (*port_type_set)(struct typec_port *, enum typec_port_type);
};
struct typec_capability {
	int type, data, prefer_role, revision;
	enum typec_accessory accessory[3];
	const struct typec_operations *ops;
	void *driver_data;
	struct fwnode_handle *fwnode;
};
static inline void *typec_get_drvdata(struct typec_port *p) { return p->drvdata; }
static inline void typec_set_pwr_opmode(struct typec_port *p, enum typec_pwr_opmode m) { }
static inline void typec_set_pwr_role(struct typec_port *p, enum typec_role r) { }
static inline void typec_set_data_role(struct typec_port *p, enum typec_data_role r) { }
static struct typec_partner sim_partner;
static inline struct typec_partner *typec_register_partner(struct typec_port *p, struct typec_partner_desc *d) { return &sim_partner; }
static inline void typec_unregister_partner(struct typec_partner *p) { }
static inline struct typec_port *typec_register_port(struct device *d, const struct typec_capability *c) { return NULL; }
static inline void typec_unregister_port(struct typec_port *p) { }
static inline int typec_get_fw_cap(struct typec_capability *c, struct fwnode_handle *f) { return 0; }

/* pm, module, driver */
struct dev_pm_ops {
	int (*prepare)(struct device *);
	void (*complete)(struct device *);
	int (*suspend)(struct device *);
	int (*resume)(struct device *);
	int (*freeze)(struct device *);
	int (*thaw)(struct device *);
	int (*poweroff)(struct device *);
	int (*restore)(struct device *);
};
#define SET_SYSTEM_SLEEP_PM_OPS(s, r) \
	.suspend = s, .resume = r, .freeze = s, .thaw = r, .poweroff = s, .restore = r,
struct of_device_id { char compatible[128]; };
struct i2c_driver {
	struct {
		const char *name;
		const struct dev_pm_ops *pm;
		const struct of_device_id *of_match_table;
	} driver;
	int (*probe)(struct i2c_client *);
	void (*remove)(struct i2c_client *);
};
#define MODULE_DEVICE_TABLE(t, n)
#define module_i2c_driver(d) static const void *sim_driver_ref __attribute__((unused)) = &d
#define MODULE_DESCRIPTION(s)
#define MODULE_LICENSE(s)

#endif
