// SPDX-License-Identifier: GPL-2.0
/*
 * Cluster-aware CPU input, wake, and DRM frame-commit booster for SM7150.
 * Strictly honors policy->max (thermal/TrustZone safe).
 */
#define pr_fmt(fmt) "cpu_input_boost: " fmt

#include <linux/atomic.h>
#include <linux/cpu.h>
#include <linux/cpufreq.h>
#include <linux/cpu_input_boost.h>
#include <linux/input.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

static unsigned int input_boost_freq_lp = CONFIG_CPU_INPUT_BOOST_FREQ_LP;
module_param(input_boost_freq_lp, uint, 0644);

static unsigned int input_boost_freq_hp = CONFIG_CPU_INPUT_BOOST_FREQ_HP;
module_param(input_boost_freq_hp, uint, 0644);

static unsigned int input_boost_ms = CONFIG_CPU_INPUT_BOOST_INPUT_MS;
module_param(input_boost_ms, uint, 0644);

static unsigned int frame_boost_ms = CONFIG_CPU_INPUT_BOOST_FRAME_MS;
module_param(frame_boost_ms, uint, 0644);

static unsigned int wake_boost_ms = CONFIG_CPU_INPUT_BOOST_WAKE_MS;
module_param(wake_boost_ms, uint, 0644);

static bool enabled = true;
module_param(enabled, bool, 0644);

static atomic_t boost_active = ATOMIC_INIT(0);
static atomic64_t boost_expires_ns = ATOMIC64_INIT(0);
static atomic64_t last_frame_kick_ns = ATOMIC64_INIT(0);
static atomic64_t last_input_kick_ns = ATOMIC64_INIT(0);

static void cib_update_work_fn(struct work_struct *work);
static void cib_unboost_work_fn(struct work_struct *work);
static DECLARE_WORK(cib_update_work, cib_update_work_fn);
static DECLARE_DELAYED_WORK(cib_unboost_work, cib_unboost_work_fn);

static bool cib_is_active(void)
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

static void update_cluster_policies(void)
{
	bool lp_done = false, hp_done = false;
	int cpu;

	get_online_cpus();
	for_each_online_cpu(cpu) {
		if (cpu < 6 && !lp_done) {
			cpufreq_update_policy(cpu);
			lp_done = true;
		} else if (cpu >= 6 && !hp_done) {
			cpufreq_update_policy(cpu);
			hp_done = true;
		}
		if (lp_done && hp_done)
			break;
	}
	put_online_cpus();
}

static void cib_update_work_fn(struct work_struct *work)
{
	update_cluster_policies();
}

static void cib_unboost_work_fn(struct work_struct *work)
{
	s64 now = ktime_to_ns(ktime_get());
	s64 exp = atomic64_read(&boost_expires_ns);

	if (now < exp) {
		mod_delayed_work(system_highpri_wq, &cib_unboost_work,
				 nsecs_to_jiffies(exp - now) + 1);
		return;
	}
	atomic_set(&boost_active, 0);
	update_cluster_policies();
}

static int cib_policy_notifier(struct notifier_block *nb,
			       unsigned long val, void *data)
{
	struct cpufreq_policy *policy = data;
	unsigned int boost_min;

	if (val != CPUFREQ_ADJUST)
		return NOTIFY_OK;
	if (!cib_is_active())
		return NOTIFY_OK;

	boost_min = (policy->cpu < 6) ? input_boost_freq_lp : input_boost_freq_hp;
	if (boost_min > policy->max)
		boost_min = policy->max;
	if (boost_min > policy->min)
		cpufreq_verify_within_limits(policy, boost_min, policy->max);

	return NOTIFY_OK;
}

static struct notifier_block cib_nb = {
	.notifier_call = cib_policy_notifier,
};

static void kick_cib(unsigned int dur_ms)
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
		queue_work(system_highpri_wq, &cib_update_work);
	mod_delayed_work(system_highpri_wq, &cib_unboost_work,
			 msecs_to_jiffies(dur_ms) + 1);
}

void cpu_input_boost_kick_frame(void)
{
	s64 now, prev;

	if (!enabled || frame_boost_ms == 0)
		return;
	now = ktime_to_ns(ktime_get());
	prev = atomic64_read(&last_frame_kick_ns);
	if (now - prev < 8 * NSEC_PER_MSEC)
		return;
	atomic64_set(&last_frame_kick_ns, now);
	kick_cib(frame_boost_ms);
}

void cpu_input_boost_kick_wake(void)
{
	kick_cib(wake_boost_ms);
}

static void cib_input_event(struct input_handle *handle, unsigned int type,
			    unsigned int code, int value)
{
	s64 now, prev;

	if (!enabled)
		return;
	if (type == EV_KEY && code == KEY_POWER && value) {
		cpu_input_boost_kick_wake();
		return;
	}
	if (input_boost_ms == 0)
		return;
	if (type == EV_KEY && code == BTN_TOUCH && !value)
		return;
	if (type == EV_ABS && code != ABS_MT_POSITION_X &&
	    code != ABS_MT_POSITION_Y && code != ABS_MT_TRACKING_ID)
		return;
	if (type == EV_KEY && code != BTN_TOUCH)
		return;

	now = ktime_to_ns(ktime_get());
	prev = atomic64_read(&last_input_kick_ns);
	if (now - prev < 16 * NSEC_PER_MSEC)
		return;
	atomic64_set(&last_input_kick_ns, now);
	kick_cib(input_boost_ms);
}

static int cib_input_connect(struct input_handler *handler,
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
	handle->name = "cpu_input_boost";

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

static void cib_input_disconnect(struct input_handle *handle)
{
	input_close_device(handle);
	input_unregister_handle(handle);
	kfree(handle);
}

static const struct input_device_id cib_input_ids[] = {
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

static struct input_handler cib_input_handler = {
	.event = cib_input_event,
	.connect = cib_input_connect,
	.disconnect = cib_input_disconnect,
	.name = "cpu_input_boost",
	.id_table = cib_input_ids,
};

static int __init cpu_input_boost_init(void)
{
	int err;

	err = cpufreq_register_notifier(&cib_nb, CPUFREQ_POLICY_NOTIFIER);
	if (err) {
		pr_err("failed to register cpufreq notifier (%d)\n", err);
		return err;
	}
	err = input_register_handler(&cib_input_handler);
	if (err) {
		pr_err("failed to register input handler (%d)\n", err);
		cpufreq_unregister_notifier(&cib_nb, CPUFREQ_POLICY_NOTIFIER);
		return err;
	}
	pr_info("initialized (lp=%u kHz, hp=%u kHz, input=%u ms, frame=%u ms, wake=%u ms)\n",
		input_boost_freq_lp, input_boost_freq_hp,
		input_boost_ms, frame_boost_ms, wake_boost_ms);
	return 0;
}
late_initcall(cpu_input_boost_init);
