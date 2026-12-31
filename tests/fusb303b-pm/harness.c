// SPDX-License-Identifier: GPL-2.0-only
/*
 * Host test for drivers/usb/typec/fusb303b.c across system sleep.
 *
 * The driver source is compiled in unchanged (FUSB_SRC) against kshim.h.
 * Work items and timers run on a virtual clock in milliseconds; timers do not
 * run while the system is asleep. The model of the rest of the chain follows
 * reMarkable's 3.29.1.0 kernel:
 *  - chipidea udc_suspend() takes a connected gadget off the bus; the
 *    composite driver's disconnect calls usb_gadget_vbus_draw(0), which
 *    reaches usb_phy_set_charger_current(0) on the nop PHY;
 *  - that schedules the PHY's chg_work only for a port the i.MX BC1.2
 *    detection typed SDP, DCP, CDP or ACA, and only when the value changes;
 *    chg_work runs the PHY's atomic notifier, i.e. fusb303b_usbphy_ncb();
 *  - on resume with the controller's power lost, the UDC drops its VBUS
 *    session (charger type cleared, one notice), and after the thaw its
 *    power_lost_work starts the session again (BC1.2 detection, one notice;
 *    a computer then configures the gadget: vbus_draw(500), one notice).
 * The charger's CHGIN limit is the last CURRENT_MAX the driver set.
 */
#include "kshim.h"

#include FUSB_SRC

int sim_verbose;

/* ---- the simulated machine ---------------------------------------------- */

#define MAX_WORKS 8
static struct work_struct *works[MAX_WORKS];
static struct delayed_work *dworks[MAX_WORKS];
static int nworks, ndworks;
static long now_ms, seq;
static int irq_depth;
static bool asleep;

struct write { long t; int ma; };
static struct write writes[256];
static int nwrites;
static int ilim_ma = -1;

static struct regmap fusb_regs;
static struct power_supply vbus_psy, fg_psy;
static struct typec_port port;
static struct usb_gadget gadget;
static struct usb_otg otg = { .gadget = &gadget };
static struct usb_phy phy = { .otg = &otg };
static struct i2c_client client = { .irq = 42 };
static struct fusb303b *chip;

/* nop PHY + i.MX glue state */
static bool chg_present;
static enum usb_charger_type port_type;	/* what BC1.2 detection finds */
static unsigned int phy_max[5];
static struct work_struct chg_work;
static bool gadget_connected;
static bool host_enumerates;		/* a computer on the other end */

void sim_register_work(struct work_struct *w)
{
	for (int i = 0; i < nworks; i++)
		if (works[i] == w)
			return;
	works[nworks++] = w;
}

void sim_register_dwork(struct delayed_work *dw)
{
	for (int i = 0; i < ndworks; i++)
		if (dworks[i] == dw)
			return;
	dworks[ndworks++] = dw;
	sim_register_work(&dw->work);
}

bool schedule_work(struct work_struct *w)
{
	if (w->pending)
		return false;
	w->pending = 1;
	w->seq = ++seq;
	return true;
}

bool schedule_delayed_work(struct delayed_work *dw, unsigned long delay)
{
	if (dw->timer_pending || dw->work.pending)
		return false;
	dw->timer_pending = 1;
	dw->due_ms = now_ms + (long)delay;
	return true;
}

bool cancel_work_sync(struct work_struct *w)
{
	bool was = w->pending;

	w->pending = 0;
	return was;
}

bool cancel_delayed_work_sync(struct delayed_work *dw)
{
	bool was = dw->timer_pending || dw->work.pending;

	dw->timer_pending = 0;
	dw->work.pending = 0;
	return was;
}

bool flush_work(struct work_struct *w)
{
	if (!w->pending)
		return false;
	w->pending = 0;
	w->func(w);
	return true;
}

bool flush_delayed_work(struct delayed_work *dw)
{
	if (dw->timer_pending) {
		dw->timer_pending = 0;
		dw->work.pending = 1;
	}
	return flush_work(&dw->work);
}

int regmap_write(struct regmap *m, unsigned int r, unsigned int v)
{
	if (r == FUSB303B_INTERRUPT || r == FUSB303B_INTERRUPT1)
		m->regs[r] &= ~v;	/* write one to clear */
	else
		m->regs[r] = v;
	return 0;
}

int power_supply_get_property(struct power_supply *psy,
			      enum power_supply_property p,
			      union power_supply_propval *v)
{
	v->intval = (p == POWER_SUPPLY_PROP_PRESENT) ? 1 : POWER_SUPPLY_HEALTH_GOOD;
	return 0;
}

int power_supply_set_property(struct power_supply *psy,
			      enum power_supply_property p,
			      const union power_supply_propval *v)
{
	if (psy == &vbus_psy && p == POWER_SUPPLY_PROP_CURRENT_MAX) {
		ilim_ma = v->intval / 1000;
		if (nwrites < 256)
			writes[nwrites++] = (struct write){ now_ms, ilim_ma };
		if (sim_verbose)
			printf("  t=%ld ilim %d mA%s\n", now_ms, ilim_ma,
			       asleep ? " (asleep)" : "");
	}
	return 0;
}

void disable_irq(int irq) { irq_depth++; }
void enable_irq(int irq) { irq_depth--; }

/* Run whatever is ready now: the threaded IRQ first, then work in order. */
static void run(void)
{
	for (;;) {
		if (irq_depth == 0 && fusb_regs.regs[FUSB303B_INTERRUPT]) {
			fusb303b_irq_handler(client.irq, chip);
			continue;
		}
		struct work_struct *next = NULL;

		for (int i = 0; i < nworks; i++)
			if (works[i]->pending && (!next || works[i]->seq < next->seq))
				next = works[i];
		if (!next)
			return;
		next->pending = 0;
		next->func(next);
	}
}

/* Let time pass (awake only: timers do not run in suspend). */
static void advance(long ms)
{
	long end = now_ms + ms;

	for (;;) {
		struct delayed_work *due = NULL;

		for (int i = 0; i < ndworks; i++)
			if (dworks[i]->timer_pending && dworks[i]->due_ms <= end &&
			    (!due || dworks[i]->due_ms < due->due_ms))
				due = dworks[i];
		if (!due)
			break;
		now_ms = due->due_ms;
		due->timer_pending = 0;
		schedule_work(&due->work);
		run();
	}
	now_ms = end;
	run();
}

/* ---- the PHY and the UDC ------------------------------------------------- */

static void phy_set_default_current(void)
{
	phy_max[SDP_TYPE] = 500;
	phy_max[DCP_TYPE] = 5000;
	phy_max[CDP_TYPE] = 1500;
	phy_max[ACA_TYPE] = 1500;
}

static void chg_work_fn(struct work_struct *w)
{
	unsigned long max = 0;

	if (chg_present)
		max = phy_max[phy.chg_type];
	else
		phy_set_default_current();
	chip->usbphy_nb.notifier_call(&chip->usbphy_nb, max, &phy);
}

/* usb_gadget_vbus_draw() -> ci_udc_vbus_draw() -> usb_phy_set_charger_current() */
static void vbus_draw(unsigned int ma)
{
	if (phy.chg_type == UNKNOWN_TYPE || phy_max[phy.chg_type] == ma)
		return;
	phy_max[phy.chg_type] = ma;
	schedule_work(&chg_work);
}

/* ci_udc_vbus_session(): CI_HDRC_CONTROLLER_VBUS_EVENT, BC1.2, chg_work */
static void vbus_session(bool on)
{
	chg_present = on;
	phy.chg_type = on ? port_type : UNKNOWN_TYPE;
	schedule_work(&chg_work);
	if (on) {
		gadget_connected = true;
		gadget.state = USB_STATE_POWERED;
	} else {
		if (gadget_connected)
			vbus_draw(0);	/* composite_disconnect() */
		gadget_connected = false;
		gadget.state = USB_STATE_NOTATTACHED;
	}
}

static void host_configures(void)
{
	if (!host_enumerates || !gadget_connected)
		return;
	gadget.state = USB_STATE_DEFAULT;
	vbus_draw(100);			/* bus reset: composite_reset() */
	gadget.state = USB_STATE_CONFIGURED;
	vbus_draw(500);			/* composite set_config(), bMaxPower */
}

/* chipidea udc_suspend(): usb_gadget_disconnect() of a connected gadget */
static void udc_suspend(void)
{
	if (gadget_connected) {
		gadget_connected = false;
		vbus_draw(0);		/* configfs -> composite_disconnect() */
	}
}

/* chipidea udc_resume() with power lost: usb_gadget_vbus_disconnect() */
static void udc_resume_power_lost(void)
{
	if (chg_present || gadget_connected)
		vbus_session(false);
}

/* ---- the cable ----------------------------------------------------------- */

enum port_kind { WALL_TYPEC_3A, TYPEC_3A_NO_BC12, WALL_DCP, PC_SDP, PC_CDP };

static void cable_in(enum port_kind k)
{
	unsigned int bc = BC_LVL_DEFAULT;

	switch (k) {
	case WALL_TYPEC_3A:	bc = BC_LVL_3_0A; port_type = DCP_TYPE; break;
	case TYPEC_3A_NO_BC12:	bc = BC_LVL_3_0A; port_type = UNKNOWN_TYPE; break;
	case WALL_DCP:		port_type = DCP_TYPE; break;
	case PC_SDP:		port_type = SDP_TYPE; break;
	case PC_CDP:		port_type = CDP_TYPE; break;
	}
	host_enumerates = (k == PC_SDP || k == PC_CDP);
	fusb_regs.regs[FUSB303B_STATUS] = FUSB303B_STATUS_ATTACH |
		FIELD_PREP(FUSB303B_STATUS_BC_LVL, bc) |
		FIELD_PREP(FUSB303B_STATUS_ORIENT, ORIENT_CC1);
	fusb_regs.regs[FUSB303B_TYPE] = FUSB303B_TYPE_SINK;
	fusb_regs.regs[FUSB303B_INTERRUPT] |= FUSB303B_INTERRUPT_ATTACH;
	if (!asleep)
		vbus_session(true);
}

static void cable_out(void)
{
	fusb_regs.regs[FUSB303B_STATUS] = 0;
	fusb_regs.regs[FUSB303B_TYPE] = 0;
	fusb_regs.regs[FUSB303B_INTERRUPT] |= FUSB303B_INTERRUPT_DETACH;
	host_enumerates = false;
	if (!asleep)
		vbus_session(false);
}

static void bc_lvl_change(unsigned int bc)
{
	fusb_regs.regs[FUSB303B_STATUS] =
		(fusb_regs.regs[FUSB303B_STATUS] & ~FUSB303B_STATUS_BC_LVL) |
		FIELD_PREP(FUSB303B_STATUS_BC_LVL, bc);
	fusb_regs.regs[FUSB303B_INTERRUPT] |= FUSB303B_INTERRUPT_BC_LVL;
}

/* Awake with the cable in and everything settled. */
static void plug_and_settle(enum port_kind k)
{
	cable_in(k);
	run();
	advance(100);
	host_configures();
	run();
	advance(3000);
}

static void setup(void)
{
	memset(&fusb_regs, 0, sizeof(fusb_regs));
	nworks = ndworks = 0;
	now_ms = seq = 0;
	irq_depth = 0;
	asleep = false;
	nwrites = 0;
	ilim_ma = -1;
	chg_present = false;
	gadget_connected = false;
	host_enumerates = false;
	gadget.state = USB_STATE_NOTATTACHED;
	phy.chg_type = UNKNOWN_TYPE;
	phy_set_default_current();
	INIT_WORK(&chg_work, chg_work_fn);

	chip = calloc(1, sizeof(*chip));
	chip->dev = &client.dev;
	chip->regmap = &fusb_regs;
	chip->port = &port;
	chip->vbus_psy = &vbus_psy;
	chip->fg_psy = &fg_psy;
	chip->usbphy = &phy;
	chip->usbphy_nb.notifier_call = fusb303b_usbphy_ncb;
	chip->usb_safe_current_ma = 50;
	port.drvdata = chip;
	client.dev.driver_data = chip;
	INIT_DELAYED_WORK(&chip->negotiate_work, fusb303b_negotiate_work);
	INIT_WORK(&chip->negotiate_entry_work, fusb303b_negotiate_entry_work);
	fusb303b_queue_charging_negotiation(chip);	/* as at probe */
	run();
	advance(2000);
}

/* ---- system sleep -------------------------------------------------------- */

enum order { UDC_FIRST, FUSB_FIRST };
struct sleep_opts {
	enum order order;
	void (*in_window)(void);	/* after prepare, before the suspend callbacks */
	bool window_runs_work;		/* the IRQ and work run before suspend */
	void (*while_asleep)(void);
	bool abort_after_prepare;
	bool power_lost;
};

static const struct dev_pm_ops *ops = &fusb303b_pm_ops;

/* Returns the CHGIN limit during the sleep, -2 when the sleep was aborted. */
static int system_sleep(const struct sleep_opts *o)
{
	int during = -2;

	if (ops->prepare)
		ops->prepare(&client.dev);	/* dpm_prepare: every device */
	run();
	if (o->in_window) {
		o->in_window();
		if (o->window_runs_work)
			run();
	}
	if (!o->abort_after_prepare) {
		if (o->order == FUSB_FIRST) {
			ops->suspend(&client.dev);
			udc_suspend();
			run();		/* system_wq is not frozen */
		} else {
			udc_suspend();
			run();
			ops->suspend(&client.dev);
		}
		asleep = true;		/* no timers, no IRQ thread */
		during = ilim_ma;
		if (o->while_asleep)
			o->while_asleep();
		asleep = false;
		if (o->power_lost)
			udc_resume_power_lost();
		run();
	}
	ops->complete(&client.dev);		/* dpm_complete */
	run();
	return during;
}

static void thaw_and_settle(void)
{
	/* ci power_lost_work on system_freezable_wq, after the thaw */
	if (fusb_regs.regs[FUSB303B_STATUS] & FUSB303B_STATUS_ATTACH)
		vbus_session(true);
	run();
	advance(150);
	host_configures();
	run();
	advance(3000);
}

/* ---- tests --------------------------------------------------------------- */

static int failures, checks;

#define CHECK(cond, ...) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		printf("FAIL %s: ", __func__); \
		printf(__VA_ARGS__); \
		printf("\n"); \
	} \
} while (0)

static const struct sleep_opts plain = { .power_lost = true };

static void test_wall_typec_udc_first(void)
{
	struct sleep_opts o = plain;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	CHECK(ilim_ma == 3000, "awake %d", ilim_ma);
	o.order = UDC_FIRST;
	CHECK(system_sleep(&o) == 3000, "asleep %d mA, expected 3000", ilim_ma);
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the wake %d", ilim_ma);
}

static void test_wall_typec_fusb_first(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	o.order = FUSB_FIRST;
	d = system_sleep(&o);
	CHECK(d == 3000, "asleep %d mA, expected 3000", d);
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the wake %d", ilim_ma);
}

static void test_typec_without_bc12_never_dropped(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(TYPEC_3A_NO_BC12);
	d = system_sleep(&o);
	CHECK(d == 3000, "asleep %d mA, expected 3000", d);
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the wake %d", ilim_ma);
}

static void test_legacy_dcp_keeps_1500(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(WALL_DCP);
	CHECK(ilim_ma == 1500, "awake %d", ilim_ma);
	d = system_sleep(&o);
	CHECK(d == 1500, "asleep %d mA, expected 1500", d);
	thaw_and_settle();
	CHECK(ilim_ma == 1500, "after the wake %d", ilim_ma);
}

static void test_computer_cdp_keeps_1500(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(PC_CDP);
	CHECK(ilim_ma == 1500, "awake %d", ilim_ma);
	d = system_sleep(&o);
	CHECK(d == 1500, "asleep %d mA, expected 1500", d);
	thaw_and_settle();
	CHECK(ilim_ma == 1500, "after the wake %d", ilim_ma);
}

/* USB 2.0: 500mA from a standard port only while configured. As stock. */
static void test_computer_sdp_follows_the_gadget(void)
{
	struct sleep_opts o = plain;
	int d;

	for (int order = UDC_FIRST; order <= FUSB_FIRST; order++) {
		setup();
		plug_and_settle(PC_SDP);
		CHECK(ilim_ma == 500, "awake %d", ilim_ma);
		o.order = order;
		d = system_sleep(&o);
		CHECK(d == 50, "order %d: asleep %d mA, expected 50", order, d);
		thaw_and_settle();
		CHECK(ilim_ma == 500, "order %d: after the wake %d", order, ilim_ma);
	}
}

/*
 * A real unplug after prepare: the IRQ thread runs and queues the entry work,
 * and suspend comes before that work runs.
 */
static void test_unplug_in_window_work_not_run(void)
{
	int d;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	if (ops->prepare)
		ops->prepare(&client.dev);
	run();
	cable_out();
	fusb303b_irq_handler(client.irq, chip);
	ops->suspend(&client.dev);
	udc_suspend();
	asleep = true;
	d = ilim_ma;
	CHECK(d == 50, "asleep after an unplug %d mA, expected the safe 50", d);
	asleep = false;
	run();
	ops->complete(&client.dev);
	run();
	advance(3000);
	CHECK(ilim_ma == 50, "after the wake, unplugged: %d", ilim_ma);
}

/* A real unplug after prepare whose entry work ran before suspend. */
static void test_unplug_in_window_work_ran(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	o.in_window = cable_out;
	o.window_runs_work = true;
	d = system_sleep(&o);
	CHECK(d == 50, "asleep after an unplug %d mA, expected 50", d);
	advance(3000);
	CHECK(ilim_ma == 50, "after the wake, unplugged: %d", ilim_ma);
}

/* A plug in the window: never more than the safe current asleep. */
static void test_plug_in_window(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	run();
	advance(2000);
	CHECK(ilim_ma == 50, "unplugged awake %d", ilim_ma);
	(void)o;
	if (ops->prepare)
		ops->prepare(&client.dev);
	cable_in(WALL_TYPEC_3A);
	run();
	ops->suspend(&client.dev);
	udc_suspend();
	run();
	asleep = true;
	d = ilim_ma;
	CHECK(d == 50, "asleep after a plug in the window %d, expected 50", d);
	asleep = false;
	udc_resume_power_lost();
	run();
	ops->complete(&client.dev);
	run();
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the wake %d", ilim_ma);
}

static void plug_wall_asleep(void) { cable_in(WALL_TYPEC_3A); }

/* Charger plugged while asleep: the pending IRQ after complete negotiates. */
static void test_plug_while_asleep(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	CHECK(ilim_ma == 50, "unplugged %d", ilim_ma);
	o.while_asleep = plug_wall_asleep;
	o.power_lost = false;
	d = system_sleep(&o);
	CHECK(d == 50, "asleep %d", d);
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the charger wake %d, expected 3000", ilim_ma);
}

static void unplug_asleep(void) { cable_out(); }

static void test_unplug_while_asleep(void)
{
	struct sleep_opts o = plain;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	o.while_asleep = unplug_asleep;
	system_sleep(&o);
	thaw_and_settle();
	CHECK(ilim_ma == 50, "after an unplug asleep %d, expected 50", ilim_ma);
}

/* Suspend aborted after prepare: complete still runs, notices count again. */
static void test_aborted_after_prepare(void)
{
	struct sleep_opts o = plain;
	int i0;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	o.abort_after_prepare = true;
	i0 = nwrites;
	system_sleep(&o);
	advance(3000);
	CHECK(ilim_ma == 3000, "after the abort %d", ilim_ma);
	for (int i = i0; i < nwrites; i++)
		CHECK(writes[i].ma == 3000, "dip to %d mA at t=%ld across an aborted sleep",
		      writes[i].ma, writes[i].t);
	i0 = nwrites;
	vbus_draw(100);			/* an awake notice */
	run();
	CHECK(nwrites > i0 && writes[i0].ma == 50,
	      "an awake notice after the abort was ignored");
	advance(1500);
	CHECK(ilim_ma == 3000, "after the awake notice %d", ilim_ma);
}

/* A Marker dark wake that sleeps again 300 ms after the thaw. */
static void test_quick_resleep(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	system_sleep(&o);
	vbus_session(true);		/* power_lost_work after the thaw */
	run();
	advance(300);
	d = system_sleep(&o);
	CHECK(d == 3000, "second sleep %d mA, expected 3000", d);
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the wake %d", ilim_ma);
}

/* Awake behaviour: the same writes at the same times as reMarkable's driver. */
static void test_awake_sequence_unchanged(void)
{
	/* reMarkable's driver (3.29.1.0) on this script, run on the host */
	static const struct write want[] = {
		{ 0, 50 }, { 1000, 50 },	/* probe, nothing attached */
		{ 2000, 50 }, { 3000, 3000 },	/* attach IRQ + VBUS notice */
		{ 5100, 50 }, { 6100, 1500 },	/* BC_LVL 3.0A -> 1.5A */
		{ 6200, 50 }, { 7200, 1500 },	/* a vbus_draw notice */
		{ 7300, 50 }, { 8300, 50 },	/* unplug */
	};
	int n = sizeof(want) / sizeof(want[0]);
	bool same = nwrites == n;

	setup();
	cable_in(WALL_TYPEC_3A);
	run();
	advance(3100);
	bc_lvl_change(BC_LVL_1_5A);
	run();
	advance(1100);
	vbus_draw(100);
	run();
	advance(1100);
	cable_out();
	run();
	advance(2000);
	same = nwrites == n;
	for (int i = 0; same && i < n; i++)
		same = writes[i].t == want[i].t && writes[i].ma == want[i].ma;
	if (!same || sim_verbose) {
		printf("  awake writes (t ms:mA):");
		for (int i = 0; i < nwrites; i++)
			printf(" %ld:%d", writes[i].t, writes[i].ma);
		printf("\n");
	}
	CHECK(same, "awake write sequence differs");
}

/*
 * A notice ignored after prepare is not lost: a computer configures the
 * gadget in the window, the suspend is aborted, the read after complete
 * finds the configured gadget.
 */
static void test_notice_in_window_read_after(void)
{
	setup();
	cable_in(PC_SDP);
	run();
	advance(3000);
	CHECK(ilim_ma == 50, "unconfigured %d", ilim_ma);
	if (ops->prepare)
		ops->prepare(&client.dev);
	run();
	host_configures();
	run();
	ops->complete(&client.dev);
	run();
	advance(1500);
	CHECK(ilim_ma == 500, "after the aborted sleep %d, expected 500", ilim_ma);
}

/*
 * A power-lost resume notifies twice: udc_resume() drops the VBUS session in
 * the device-resume phase (before .complete, before userspace), then
 * ci_power_lost_work starts it again after the thaw (BC1.2, one more notice).
 * The first must write nothing; the second is a fresh VBUS session and takes
 * the awake path (safe current, the port read 1000 ms later).
 */
static void test_resume_notices_two(void)
{
	struct sleep_opts o = plain;
	int i0, t50 = -1, t_back = -1;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	i0 = nwrites;
	system_sleep(&o);
	for (int i = i0; i < nwrites; i++)
		CHECK(writes[i].ma == 3000, "%d mA written at t=%ld between the sleep and .complete",
		      writes[i].ma, writes[i].t);
	i0 = nwrites;
	thaw_and_settle();
	for (int i = i0; i < nwrites; i++) {
		if (writes[i].ma == 50)
			t50 = (int)writes[i].t;
		else if (t50 >= 0 && t_back < 0)
			t_back = (int)writes[i].t;
	}
	CHECK(ilim_ma == 3000, "after the thaw %d", ilim_ma);
	CHECK(t50 < 0 || t_back >= 0, "no write after the 50 mA dip at t=%d", t50);
	CHECK(t50 < 0 || t_back < 0 || t_back - t50 <= 1000,
	      "the second notice's dip lasted %d ms", t_back - t50);
}

/* The second notice comes late (1.6 s after the wake), the next sleep 0.2 s later. */
static void test_late_second_notice_then_resleep(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	system_sleep(&o);
	advance(1600);
	vbus_session(true);
	run();
	advance(200);
	d = system_sleep(&o);
	CHECK(d == 3000, "second sleep %d mA, expected 3000", d);
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the wake %d", ilim_ma);
}

/* The next sleep starts before power_lost_work ran (it is freezable). */
static void test_resleep_before_second_notice(void)
{
	struct sleep_opts o = plain;
	int d;

	setup();
	plug_and_settle(WALL_TYPEC_3A);
	system_sleep(&o);
	advance(100);
	d = system_sleep(&o);
	CHECK(d == 3000, "second sleep %d mA, expected 3000", d);
	thaw_and_settle();
	CHECK(ilim_ma == 3000, "after the wake %d", ilim_ma);
}

int main(int argc, char **argv)
{
	sim_verbose = argc > 1 && !strcmp(argv[1], "-v");

	test_awake_sequence_unchanged();
	test_wall_typec_udc_first();
	test_wall_typec_fusb_first();
	test_typec_without_bc12_never_dropped();
	test_legacy_dcp_keeps_1500();
	test_computer_cdp_keeps_1500();
	test_computer_sdp_follows_the_gadget();
	test_unplug_in_window_work_not_run();
	test_unplug_in_window_work_ran();
	test_plug_in_window();
	test_plug_while_asleep();
	test_unplug_while_asleep();
	test_aborted_after_prepare();
	test_quick_resleep();
	test_notice_in_window_read_after();
	test_resume_notices_two();
	test_late_second_notice_then_resleep();
	test_resleep_before_second_notice();

	printf("RESULT checks=%d failures=%d\n", checks, failures);
	return failures ? 1 : 0;
}
