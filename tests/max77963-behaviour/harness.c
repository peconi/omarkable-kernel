// SPDX-License-Identifier: GPL-2.0-only
/*
 * Host test of the charge behaviour of drivers/power/supply/max77963-charger.c
 * (patches/0011): CHG_CNFG_00.MODE 0x4, DC-DC on and charger off, as the
 * standard power_supply charge_behaviour "inhibit-charge".
 *
 * The driver source is compiled in unchanged (MAX_SRC) against kshim.h and
 * probed on a fake regmap. The sysfs side is a model of this kernel's
 * drivers/power/supply/power_supply_sysfs.c: an attribute exists when the
 * property is in desc->properties, a store matches the enum's text (else an
 * integer) and calls set_property, charge_behaviour shows every available
 * value with the current one in brackets, and a uevent skips a property that
 * returns -ENODATA or -ENODEV and fails on any other error. fusb303b's VBUS
 * switch is fusb303b_vbus_switch(): set_property(CHARGER_MODE, Charger) at
 * every detach, OTG Supply for a host-role attach.
 *
 *   run.sh MAX77963_CHARGER_C [-v]
 */
#include "kshim.h"

#include MAX_SRC

int sim_verbose, sim_warn, sim_errs;
long sim_unlocks, sim_uninit;
struct mutex *sim_last_locked;
struct regmap sim_map;
struct power_supply sim_psy[4];
int sim_npsy;

struct access {
	bool write;
	unsigned int val;
	struct mutex *lock;	/* the last mutex taken, if still held */
	long unlocks;
};
static struct access acc[64];
static int nacc;

void sim_reg_access(unsigned int reg, bool write, unsigned int val)
{
	if (reg != CHG_CNFG_00 || nacc >= (int)ARRAY_SIZE(acc))
		return;
	acc[nacc].write = write;
	acc[nacc].val = val;
	acc[nacc].lock = sim_last_locked && sim_last_locked->held ? sim_last_locked : NULL;
	acc[nacc].unlocks = sim_unlocks;
	nacc++;
}

static int checks, failures;
static const char *cur_case;
#define CHECK(cond, ...) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		printf("FAIL %s: ", cur_case); \
		printf(__VA_ARGS__); \
		printf("\n"); \
	} \
} while (0)

/* power_supply_sysfs.c model */
static const char * const behaviour_text[] = { "auto", "inhibit-charge", "force-discharge" };
static const char * const mode_text[] = { "Charger", "OTG Supply", "Off" };

static bool listed(struct power_supply *psy, enum power_supply_property p)
{
	size_t i;

	for (i = 0; i < psy->desc->num_properties; i++)
		if (psy->desc->properties[i] == p)
			return true;
	return false;
}

static int show(struct power_supply *psy, enum power_supply_property p, char *buf)
{
	union power_supply_propval v = { .intval = 0x5a5a };
	int ret, i, n = 0;
	bool match = false;

	buf[0] = 0;
	if (!listed(psy, p))
		return -ENOENT;		/* no such attribute */
	ret = psy->desc->get_property(psy, p, &v);
	if (ret < 0)
		return ret;
	if (p == POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR) {
		for (i = 0; i < 3; i++) {
			if (!(psy->desc->charge_behaviours & BIT(i)))
				continue;
			n += sprintf(buf + n, i == v.intval ? "[%s] " : "%s ", behaviour_text[i]);
			match |= i == v.intval;
		}
		if (!match)
			return -EINVAL;
		if (n)
			buf[n - 1] = '\n';
		return n;
	}
	if (p == POWER_SUPPLY_PROP_CHARGER_MODE && v.intval >= 0 && v.intval < 3)
		return sprintf(buf, "%s\n", mode_text[v.intval]);
	return sprintf(buf, "%d\n", v.intval);
}

static int store(struct power_supply *psy, enum power_supply_property p, const char *s)
{
	const char * const *text = p == POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR ? behaviour_text : mode_text;
	union power_supply_propval v;
	size_t len = strcspn(s, "\n");
	char *end;
	int i;

	if (!listed(psy, p))
		return -ENOENT;
	if (psy->desc->property_is_writeable(psy, p) <= 0)
		return -EACCES;
	v.intval = -1000;
	for (i = 0; i < 3; i++)
		if (strlen(text[i]) == len && !strncmp(text[i], s, len))
			v.intval = i;
	if (v.intval == -1000) {
		long l = strtol(s, &end, 10);

		if (end == s)
			return -EINVAL;
		v.intval = (int)l;
	}
	return psy->desc->set_property(psy, p, &v);
}

/* the uevent: 0 = sent, with or without the property; <0 = not sent */
static int uevent_has(struct power_supply *psy, enum power_supply_property p, bool *has)
{
	char buf[PAGE_SIZE];
	int ret = show(psy, p, buf);

	*has = ret >= 0;
	if (ret == -ENODEV || ret == -ENODATA)
		return 0;
	return ret < 0 ? ret : 0;
}

static struct device_node node;
static struct i2c_client client = { .dev = { .of_node = &node } };
static struct max77963 *priv;
static struct power_supply *chg;

static unsigned int mode(void) { return sim_map.reg[CHG_CNFG_00] & 0xf; }
static void set_mode_raw(unsigned int m) { sim_map.reg[CHG_CNFG_00] = (sim_map.reg[CHG_CNFG_00] & 0xf0) | m; }
static int vbus_switch(bool on)		/* fusb303b_vbus_switch() */
{
	union power_supply_propval v = { .intval = on ? POWER_SUPPLY_MODE_OTG_SUPPLY :
						    POWER_SUPPLY_MODE_CHARGER };

	return chg->desc->set_property(chg, POWER_SUPPLY_PROP_CHARGER_MODE, &v);
}

static void begin(const char *name)
{
	cur_case = name;
	set_mode_raw(MODE_CHARGER_BUCK);
	nacc = 0;
	sim_errs = 0;
	if (sim_verbose)
		printf("case %s\n", name);
}

#define B POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR
#define M POWER_SUPPLY_PROP_CHARGER_MODE

int main(int argc, char **argv)
{
	char buf[PAGE_SIZE];
	bool has;
	int ret, i, r, w;

	sim_verbose = argc > 1 && !strcmp(argv[1], "-v");
	sim_map.reg[CHG_CNFG_00] = 0x05;	/* reset value */
	sim_map.reg[CHG_DETAILS_01] = 0x08;	/* charger off */

	cur_case = "probe";
	ret = max77963_driver.probe(&client);
	CHECK(ret == 0, "probe returned %d", ret);
	if (ret)
		goto out;
	priv = i2c_get_clientdata(&client);
	chg = priv->charger;
	CHECK(mode() == MODE_CHARGER_BUCK && (sim_map.reg[CHG_CNFG_00] & 0x80),
	      "after probe CHG_CNFG_00 0x%02x, want COMM_MODE and MODE 0x5", sim_map.reg[CHG_CNFG_00]);

	begin("listed and writable");
	CHECK(listed(chg, B), "charge_behaviour is not a property of max77963-charger");
	CHECK(listed(chg, B) && chg->desc->property_is_writeable(chg, B) > 0, "charge_behaviour not writable");
	ret = show(chg, B, buf);
	CHECK(ret > 0 && !strcmp(buf, "[auto] inhibit-charge force-discharge\n"),
	      "read %d '%s', want '[auto] inhibit-charge force-discharge'", ret, buf);

	begin("inhibit-charge is MODE 0x4");
	ret = store(chg, B, "inhibit-charge\n");
	CHECK(ret == 0, "store returned %d", ret);
	CHECK(mode() == 0x4, "MODE 0x%x, want 0x4", mode());
	CHECK(sim_map.reg[CHG_CNFG_00] & 0x80, "COMM_MODE lost: 0x%02x", sim_map.reg[CHG_CNFG_00]);
	ret = show(chg, B, buf);
	CHECK(ret > 0 && !strcmp(buf, "auto [inhibit-charge] force-discharge\n"), "read %d '%s'", ret, buf);

	begin("charger_mode at MODE 0x4");
	set_mode_raw(0x4);
	ret = show(chg, M, buf);
	CHECK(ret == -ENODATA, "charger_mode read %d '%s', want -ENODATA (no name for buck only)",
	      ret, buf);
	CHECK(sim_errs == 0, "%d driver errors logged (\"Unknown charger mode\")", sim_errs);
	ret = uevent_has(chg, M, &has);
	CHECK(ret == 0 && !has, "uevent %d, CHARGER_MODE %s", ret, has ? "present" : "absent");
	ret = uevent_has(chg, B, &has);
	CHECK(ret == 0 && has, "uevent %d, CHARGE_BEHAVIOUR %s", ret, has ? "present" : "absent");

	begin("force-discharge is Off, auto is Charger");
	ret = store(chg, B, "force-discharge");
	CHECK(ret == 0 && mode() == MODE_ALL_OFF, "store %d, MODE 0x%x, want 0x0", ret, mode());
	ret = show(chg, M, buf);
	CHECK(ret > 0 && !strcmp(buf, "Off\n"), "charger_mode '%s', want Off", buf);
	ret = store(chg, B, "auto");
	CHECK(ret == 0 && mode() == MODE_CHARGER_BUCK, "store %d, MODE 0x%x, want 0x5", ret, mode());
	ret = show(chg, M, buf);
	CHECK(ret > 0 && !strcmp(buf, "Charger\n"), "charger_mode '%s', want Charger", buf);

	begin("charger_mode Off reads force-discharge");
	ret = store(chg, M, "Off");
	CHECK(ret == 0 && mode() == MODE_ALL_OFF, "charger_mode store %d, MODE 0x%x", ret, mode());
	ret = show(chg, B, buf);
	CHECK(ret > 0 && !strcmp(buf, "auto inhibit-charge [force-discharge]\n"), "read %d '%s'", ret, buf);

	begin("detach ends a hold");
	store(chg, B, "inhibit-charge");
	ret = vbus_switch(false);
	CHECK(ret == 0 && mode() == MODE_CHARGER_BUCK, "detach write %d, MODE 0x%x, want 0x5", ret, mode());
	ret = show(chg, B, buf);
	CHECK(ret > 0 && !strcmp(buf, "[auto] inhibit-charge force-discharge\n"), "read %d '%s'", ret, buf);

	begin("OTG supply is never ended");
	ret = vbus_switch(true);
	CHECK(ret == 0 && mode() == MODE_OTG_BUCK_BOOST, "attach write %d, MODE 0x%x", ret, mode());
	ret = store(chg, B, "inhibit-charge");
	CHECK(ret == -EBUSY, "inhibit-charge over OTG returned %d, want -EBUSY", ret);
	ret = store(chg, B, "auto");
	CHECK(ret == -EBUSY, "auto over OTG returned %d, want -EBUSY", ret);
	ret = store(chg, B, "force-discharge");
	CHECK(ret == -EBUSY, "force-discharge over OTG returned %d, want -EBUSY", ret);
	CHECK(mode() == MODE_OTG_BUCK_BOOST, "MODE 0x%x, want 0xA kept", mode());
	ret = show(chg, B, buf);
	CHECK(ret == -ENODATA, "charge_behaviour in OTG read %d '%s', want -ENODATA", ret, buf);
	ret = show(chg, M, buf);
	CHECK(ret > 0 && !strcmp(buf, "OTG Supply\n"), "charger_mode '%s'", buf);
	ret = uevent_has(chg, B, &has);
	CHECK(ret == 0 && !has, "uevent %d in OTG", ret);
	ret = vbus_switch(false);
	CHECK(ret == 0 && mode() == MODE_CHARGER_BUCK, "detach after OTG: MODE 0x%x", mode());

	begin("invalid values");
	{
		static const char * const bad[] = { "3", "-1", "99", "inhibit", "Buck", "" };

		for (i = 0; i < (int)ARRAY_SIZE(bad); i++) {
			ret = store(chg, B, bad[i]);
			CHECK(ret == -EINVAL && mode() == MODE_CHARGER_BUCK,
			      "store '%s' returned %d, MODE 0x%x", bad[i], ret, mode());
		}
		ret = store(chg, B, "1");	/* an integer is the enum value */
		CHECK(ret == 0 && mode() == 0x4, "store '1' returned %d, MODE 0x%x", ret, mode());
	}

	begin("register aliases");
	{
		static const struct { unsigned int m; int want; } al[] = {
			{ 0x1, 2 }, { 0x2, 2 }, { 0x3, 2 }, { 0x6, 0 }, { 0x7, 0 }, { 0x8, -ENODATA },
		};

		for (i = 0; i < (int)ARRAY_SIZE(al); i++) {
			union power_supply_propval v = { .intval = 0x5a5a };

			set_mode_raw(al[i].m);
			if (!listed(chg, B)) {
				CHECK(0, "no charge_behaviour");
				break;
			}
			ret = chg->desc->get_property(chg, B, &v);
			CHECK(al[i].want < 0 ? ret == al[i].want : (ret == 0 && v.intval == al[i].want),
			      "MODE 0x%x: ret %d value %d, want %d", al[i].m, ret, v.intval, al[i].want);
		}
		set_mode_raw(0x7);	/* the top of the charger range: still writable */
		ret = store(chg, B, "inhibit-charge");
		CHECK(ret == 0 && mode() == 0x4, "store at MODE 0x7: %d, MODE 0x%x", ret, mode());
		set_mode_raw(0x8);
		sim_errs = 0;
		ret = show(chg, M, buf);
		CHECK(ret == -ENODATA, "charger_mode at a reserved MODE read %d '%s', want -ENODATA",
		      ret, buf);
		ret = store(chg, B, "auto");
		CHECK(ret == -EBUSY && mode() == 0x8, "store over a reserved MODE: %d, MODE 0x%x", ret, mode());
	}

	begin("serialised with charger_mode");
	ret = store(chg, B, "inhibit-charge");
	for (r = -1, w = -1, i = 0; i < nacc; i++) {
		if (!acc[i].write && r < 0)
			r = i;
		if (acc[i].write)
			w = i;
	}
	CHECK(ret == 0 && r >= 0 && w > r, "store %d: CHG_CNFG_00 read %d write %d", ret, r, w);
	if (r >= 0 && w > r) {
		struct mutex *l = acc[r].lock;

		CHECK(l && acc[w].lock == l && acc[w].unlocks == acc[r].unlocks,
		      "the MODE read and write are not under one held mutex");
		nacc = 0;
		vbus_switch(false);
		for (w = -1, i = 0; i < nacc; i++)
			if (acc[i].write)
				w = i;
		CHECK(w >= 0 && l && acc[w].lock == l, "the charger_mode write does not take that mutex");
		CHECK(!l || l->held == 0, "mutex left held");
	}

	begin("shutdown gives charging back");
	ret = store(chg, B, "inhibit-charge");
	max77963_driver.shutdown(&client);
	CHECK(mode() == MODE_CHARGER_BUCK, "after shutdown MODE 0x%x, want 0x5", mode());

	cur_case = "mutexes";
	CHECK(sim_uninit == 0, "%ld mutex_lock() calls on a mutex probe did not initialise", sim_uninit);

out:
	printf("RESULT checks=%d failures=%d\n", checks, failures);
	return failures ? 1 : 0;
}
