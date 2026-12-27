/*
 * HyperKernel Qualcomm Sound Control (/sys/kernel/sound_control/)
 *
 * Compatible with FKM / SmartPack Kernel Manager gain sliders for Bolero
 * RX/TX digital gains, WCD937x Hi-Fi (LOHIFI) power mode, and TAS2562
 * speaker amplifier output level.
 */

#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/mutex.h>
#include <linux/export.h>
#include <sound/hyper_sound_control.h>

#define SC_GAIN_MIN	-20
#define SC_GAIN_MAX	20
#define SC_SPK_MIN	-10
#define SC_SPK_MAX	6

static int hp_gain_l;
static int hp_gain_r;
static int mic_gain;
static int speaker_gain;
static bool high_perf_mode;

static DEFINE_MUTEX(sc_cb_lock);
static hyper_sc_apply_cb_t bolero_cb;
static hyper_sc_apply_cb_t spk_cb;

static struct kobject *sound_control_kobj;

void hyper_sc_register_bolero_cb(hyper_sc_apply_cb_t cb)
{
	mutex_lock(&sc_cb_lock);
	bolero_cb = cb;
	mutex_unlock(&sc_cb_lock);
}
EXPORT_SYMBOL_GPL(hyper_sc_register_bolero_cb);

void hyper_sc_register_spk_cb(hyper_sc_apply_cb_t cb)
{
	mutex_lock(&sc_cb_lock);
	spk_cb = cb;
	mutex_unlock(&sc_cb_lock);
}
EXPORT_SYMBOL_GPL(hyper_sc_register_spk_cb);

int hyper_sc_get_hp_gain_l(void)
{
	return READ_ONCE(hp_gain_l);
}
EXPORT_SYMBOL_GPL(hyper_sc_get_hp_gain_l);

int hyper_sc_get_hp_gain_r(void)
{
	return READ_ONCE(hp_gain_r);
}
EXPORT_SYMBOL_GPL(hyper_sc_get_hp_gain_r);

int hyper_sc_get_mic_gain(void)
{
	return READ_ONCE(mic_gain);
}
EXPORT_SYMBOL_GPL(hyper_sc_get_mic_gain);

int hyper_sc_get_speaker_gain(void)
{
	return READ_ONCE(speaker_gain);
}
EXPORT_SYMBOL_GPL(hyper_sc_get_speaker_gain);

bool hyper_sc_high_perf_mode(void)
{
	return READ_ONCE(high_perf_mode);
}
EXPORT_SYMBOL_GPL(hyper_sc_high_perf_mode);

static void notify_bolero(void)
{
	hyper_sc_apply_cb_t cb;

	mutex_lock(&sc_cb_lock);
	cb = bolero_cb;
	if (cb)
		cb();
	mutex_unlock(&sc_cb_lock);
}

static void notify_spk(void)
{
	hyper_sc_apply_cb_t cb;

	mutex_lock(&sc_cb_lock);
	cb = spk_cb;
	if (cb)
		cb();
	mutex_unlock(&sc_cb_lock);
}

static ssize_t headphone_gain_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%d %d\n",
			 READ_ONCE(hp_gain_l), READ_ONCE(hp_gain_r));
}

static ssize_t headphone_gain_store(struct kobject *kobj,
				    struct kobj_attribute *attr,
				    const char *buf, size_t count)
{
	int lval = 0, rval = 0, parsed;

	parsed = sscanf(buf, "%d %d", &lval, &rval);
	if (parsed == 1)
		rval = lval;
	else if (parsed != 2)
		return -EINVAL;

	lval = clamp(lval, SC_GAIN_MIN, SC_GAIN_MAX);
	rval = clamp(rval, SC_GAIN_MIN, SC_GAIN_MAX);
	WRITE_ONCE(hp_gain_l, lval);
	WRITE_ONCE(hp_gain_r, rval);
	notify_bolero();
	return count;
}

static ssize_t mic_gain_show(struct kobject *kobj,
			     struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", READ_ONCE(mic_gain));
}

static ssize_t mic_gain_store(struct kobject *kobj,
			      struct kobj_attribute *attr,
			      const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;
	val = clamp(val, SC_GAIN_MIN, SC_GAIN_MAX);
	WRITE_ONCE(mic_gain, val);
	notify_bolero();
	return count;
}

static ssize_t speaker_gain_show(struct kobject *kobj,
				 struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", READ_ONCE(speaker_gain));
}

static ssize_t speaker_gain_store(struct kobject *kobj,
				  struct kobj_attribute *attr,
				  const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;
	val = clamp(val, SC_SPK_MIN, SC_SPK_MAX);
	WRITE_ONCE(speaker_gain, val);
	notify_spk();
	return count;
}

static ssize_t high_perf_mode_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n",
			 READ_ONCE(high_perf_mode) ? 1 : 0);
}

static ssize_t high_perf_mode_store(struct kobject *kobj,
				    struct kobj_attribute *attr,
				    const char *buf, size_t count)
{
	unsigned int val = 0;

	if (kstrtouint(buf, 10, &val))
		return -EINVAL;
	WRITE_ONCE(high_perf_mode, val != 0);
	return count;
}

static ssize_t version_show(struct kobject *kobj,
			    struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "HyperSound 1.0\n");
}

static struct kobj_attribute headphone_gain_attr =
	__ATTR(headphone_gain, 0664, headphone_gain_show, headphone_gain_store);
static struct kobj_attribute mic_gain_attr =
	__ATTR(mic_gain, 0664, mic_gain_show, mic_gain_store);
static struct kobj_attribute speaker_gain_attr =
	__ATTR(speaker_gain, 0664, speaker_gain_show, speaker_gain_store);
static struct kobj_attribute high_perf_mode_attr =
	__ATTR(high_perf_mode, 0664, high_perf_mode_show, high_perf_mode_store);
static struct kobj_attribute version_attr =
	__ATTR(version, 0444, version_show, NULL);

static struct attribute *sound_control_attrs[] = {
	&headphone_gain_attr.attr,
	&mic_gain_attr.attr,
	&speaker_gain_attr.attr,
	&high_perf_mode_attr.attr,
	&version_attr.attr,
	NULL,
};

static const struct attribute_group sound_control_attr_group = {
	.attrs = sound_control_attrs,
};

static int __init hyper_sound_control_init(void)
{
	int ret;

	sound_control_kobj = kobject_create_and_add("sound_control",
						    kernel_kobj);
	if (!sound_control_kobj)
		return -ENOMEM;

	ret = sysfs_create_group(sound_control_kobj,
				 &sound_control_attr_group);
	if (ret) {
		kobject_put(sound_control_kobj);
		sound_control_kobj = NULL;
		return ret;
	}

	pr_info("hyper_sound_control: initialized (/sys/kernel/sound_control)\n");
	return 0;
}
late_initcall(hyper_sound_control_init);
