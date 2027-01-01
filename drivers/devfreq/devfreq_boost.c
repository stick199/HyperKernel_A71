// SPDX-License-Identifier: GPL-2.0
/*
 * Lightweight input & DRM frame-commit devfreq booster for SM7150 (kgsl/cpubw/llcc).
 * All boost targets are strictly clamped to each device's thermal/OPP max_freq.
 */
#define pr_fmt(fmt) "devfreq_boost: " fmt

#include <linux/atomic.h>
#include <linux/cpu.h>
#include <linux/devfreq.h>
#include <linux/devfreq_boost.h>
#include <linux/input.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/workqueue.h>

#include "governor.h"

#define MAX_BOOST_DEVS 8

enum df_boost_kind {
	DF_BOOST_NONE = 0,
	DF_BOOST_GPU,
	DF_BOOST_BW,
};

struct df_boost_entry {
	struct devfreq *df;
	enum df_boost_kind kind;
};

static unsigned int gpu_boost_freq = CONFIG_DEVFREQ_BOOST_GPU_FREQ;
module_param(gpu_boost_freq, uint, 0644);

static unsigned int bw_boost_pct = CONFIG_DEVFREQ_BOOST_BW_PCT;
module_param(bw_boost_pct, uint, 0644);

static unsigned int input_boost_ms = CONFIG_DEVFREQ_BOOST_INPUT_MS;
module_param(input_boost_ms, uint, 0644);

static unsigned int frame_boost_ms = CONFIG_DEVFREQ_BOOST_FRAME_MS;
module_param(frame_boost_ms, uint, 0644);

static bool enabled = true;
module_param(enabled, bool, 0644);

static DEFINE_MUTEX(boost_list_lock);
static struct df_boost_entry boost_devs[MAX_BOOST_DEVS];
static atomic_t boost_active = ATOMIC_INIT(0);
static atomic64_t boost_expires_ns = ATOMIC64_INIT(0);
static atomic64_t last_frame_kick_ns = ATOMIC64_INIT(0);
static atomic64_t last_input_kick_ns = ATOMIC64_INIT(0);

static void devfreq_boost_work_fn(struct work_struct *work);
static void devfreq_unboost_work_fn(struct work_struct *work);
static DECLARE_WORK(boost_work, devfreq_boost_work_fn);
static DECLARE_DELAYED_WORK(unboost_work, devfreq_unboost_work_fn);

static enum df_boost_kind classify_devfreq(struct devfreq *df)
{
	const char *pname = (df && df->dev.parent) ? dev_name(df->dev.parent) : "";
	const char *dname = df ? dev_name(&df->dev) : "";

	if (strnstr(pname, "kgsl-3d0", 64) || strnstr(dname, "kgsl-3d0", 64))
		return DF_BOOST_GPU;
	if (strnstr(pname, "cpubw", 64) || strnstr(dname, "cpubw", 64) ||
	    strnstr(pname, "llcc", 64) || strnstr(dname, "llcc", 64))
		return DF_BOOST_BW;
	return DF_BOOST_NONE;
}

void devfreq_boost_register_dev(struct devfreq *df)
{
	enum df_boost_kind kind;
	int i;

	kind = classify_devfreq(df);
	if (kind == DF_BOOST_NONE)
		return;

	mutex_lock(&boost_list_lock);
	for (i = 0; i < MAX_BOOST_DEVS; i++) {
		if (boost_devs[i].df == df)
			goto out;
	}
	for (i = 0; i < MAX_BOOST_DEVS; i++) {
		if (!boost_devs[i].df) {
			boost_devs[i].df = df;
			boost_devs[i].kind = kind;
			pr_info("registered %s (kind=%d)\n",
				dev_name(&df->dev), kind);
			break;
		}
	}
out:
	mutex_unlock(&boost_list_lock);
}

void devfreq_boost_unregister_dev(struct devfreq *df)
{
	int i;

	mutex_lock(&boost_list_lock);
	for (i = 0; i < MAX_BOOST_DEVS; i++) {
		if (boost_devs[i].df == df) {
			boost_devs[i].df = NULL;
			boost_devs[i].kind = DF_BOOST_NONE;
			break;
		}
	}
	mutex_unlock(&boost_list_lock);
}

bool devfreq_boost_is_active(void)
{
	s64 now, exp;

	if (!enabled || !atomic_read(&boost_active))
		return false;
	now = ktime_to_ns(ktime_get());
	exp = atomic64_read(&boost_expires_ns);
	if (now >= exp) {
		atomic_set(&boost_active, 0);
		return false;
	}
	return true;
}

static unsigned long calc_table_max(struct devfreq *df)
{
	unsigned long hi = df->max_freq;
	int i;

	if (df->profile && df->profile->freq_table) {
		for (i = 0; i < df->profile->max_state; i++) {
			if (df->profile->freq_table[i] > hi)
				hi = df->profile->freq_table[i];
		}
	}
	return hi;
}

unsigned long devfreq_boost_apply(struct devfreq *df, unsigned long freq)
{
	enum df_boost_kind kind;
	unsigned long floor = 0, hi;

	if (!devfreq_boost_is_active())
		return freq;

	kind = classify_devfreq(df);
	if (kind == DF_BOOST_GPU) {
		floor = gpu_boost_freq;
	} else if (kind == DF_BOOST_BW) {
		unsigned int pct = min_t(unsigned int, bw_boost_pct, 100U);

		hi = df->max_freq ? df->max_freq : calc_table_max(df);
		if (hi > 0 && pct > 0)
			floor = (hi / 100UL) * pct;
	}

	if (floor > freq)
		freq = floor;
	return freq;
}

static void refresh_boost_devs(void)
{
	int i;

	mutex_lock(&boost_list_lock);
	for (i = 0; i < MAX_BOOST_DEVS; i++) {
		struct devfreq *df = boost_devs[i].df;

		if (!df)
			continue;
		mutex_lock(&df->lock);
		if (df->governor)
			update_devfreq(df);
		mutex_unlock(&df->lock);
	}
	mutex_unlock(&boost_list_lock);
}

static void devfreq_boost_work_fn(struct work_struct *work)
{
	refresh_boost_devs();
}

static void devfreq_unboost_work_fn(struct work_struct *work)
{
	s64 now = ktime_to_ns(ktime_get());
	s64 exp = atomic64_read(&boost_expires_ns);

	if (now < exp) {
		mod_delayed_work(system_highpri_wq, &unboost_work,
				 nsecs_to_jiffies(exp - now) + 1);
		return;
	}
	atomic_set(&boost_active, 0);
	refresh_boost_devs();
}

static void kick_boost(unsigned int dur_ms)
{
	s64 now, new_exp, cur_exp;
	bool was_active;

	if (!enabled || dur_ms == 0)
		return;

	now = ktime_to_ns(ktime_get());
	new_exp = now + (s64)dur_ms * NSEC_PER_MSEC;
	cur_exp = atomic64_read(&boost_expires_ns);
	if (new_exp > cur_exp)
		atomic64_set(&boost_expires_ns, new_exp);

	was_active = atomic_xchg(&boost_active, 1) != 0;
	if (!was_active)
		queue_work(system_highpri_wq, &boost_work);
	mod_delayed_work(system_highpri_wq, &unboost_work,
			 msecs_to_jiffies(dur_ms) + 1);
}

void devfreq_boost_kick_frame(void)
{
	s64 now, prev, min_gap_ns;

	if (!enabled || frame_boost_ms == 0)
		return;
	now = ktime_to_ns(ktime_get());
	prev = atomic64_read(&last_frame_kick_ns);
	min_gap_ns = 8 * NSEC_PER_MSEC;
	if (now - prev < min_gap_ns)
		return;
	atomic64_set(&last_frame_kick_ns, now);
	kick_boost(frame_boost_ms);
}

static void df_input_event(struct input_handle *handle, unsigned int type,
			   unsigned int code, int value)
{
	s64 now, prev;

	if (!enabled || input_boost_ms == 0)
		return;
	if (type == EV_KEY && code == BTN_TOUCH && !value)
		return;
	if (type == EV_ABS && code != ABS_MT_POSITION_X &&
	    code != ABS_MT_POSITION_Y && code != ABS_MT_TRACKING_ID)
		return;
	if (type == EV_KEY && code != BTN_TOUCH && code != KEY_POWER)
		return;

	now = ktime_to_ns(ktime_get());
	prev = atomic64_read(&last_input_kick_ns);
	if (now - prev < 16 * NSEC_PER_MSEC)
		return;
	atomic64_set(&last_input_kick_ns, now);
	kick_boost(input_boost_ms);
}

static int df_input_connect(struct input_handler *handler,
			    struct input_dev *dev,
			    const struct input_device_id *id)
{
	struct input_handle *handle;
	int err;

	handle = kzalloc(sizeof(*handle), GFP_KERNEL);
	if (!handle)
		return -ENOMEM;

	handle->dev = dev;
	handle->handler = handler;
	handle->name = "devfreq_boost";

	err = input_register_handle(handle);
	if (err)
		goto err_free;

	err = input_open_device(handle);
	if (err)
		goto err_unreg;

	return 0;

err_unreg:
	input_unregister_handle(handle);
err_free:
	kfree(handle);
	return err;
}

static void df_input_disconnect(struct input_handle *handle)
{
	input_close_device(handle);
	input_unregister_handle(handle);
	kfree(handle);
}

static const struct input_device_id df_input_ids[] = {
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT,
		.evbit = { BIT_MASK(EV_ABS) },
	},
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT,
		.evbit = { BIT_MASK(EV_KEY) },
	},
	{ },
};

static struct input_handler df_input_handler = {
	.event = df_input_event,
	.connect = df_input_connect,
	.disconnect = df_input_disconnect,
	.name = "devfreq_boost",
	.id_table = df_input_ids,
};

static int __init devfreq_boost_init(void)
{
	int err = input_register_handler(&df_input_handler);

	if (err)
		pr_err("failed to register input handler (%d)\n", err);
	else
		pr_info("initialized (gpu=%u Hz, bw=%u%%, input=%u ms, frame=%u ms)\n",
			gpu_boost_freq, bw_boost_pct, input_boost_ms, frame_boost_ms);
	return err;
}
late_initcall(devfreq_boost_init);
