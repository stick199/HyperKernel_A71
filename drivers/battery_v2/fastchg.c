/*
 * USB Force Fast Charge sysfs interface (/sys/kernel/fast_charge/)
 *
 * Allows raising standard USB SDP input/charging current from 500 mA to
 * 900 mA (configurable 500..1500 mA) while keeping AICL and thermal limits
 * fully active.
 *
 * Samsung native bypass charging / battery protection nodes remain available:
 *   /sys/class/power_supply/battery/batt_slate_mode
 *   /sys/class/power_supply/battery/store_mode
 */

#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/fastchg.h>

int force_fast_charge = 1;
int fast_charge_usb_ma = FAST_CHARGE_USB_DEFAULT_MA;

static ssize_t force_fast_charge_show(struct kobject *kobj,
				      struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", READ_ONCE(force_fast_charge));
}

static ssize_t force_fast_charge_store(struct kobject *kobj,
				       struct kobj_attribute *attr,
				       const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;
	if (val < 0 || val > 1)
		return -EINVAL;

	WRITE_ONCE(force_fast_charge, val);
	return count;
}

static ssize_t usb_charge_level_show(struct kobject *kobj,
				     struct kobj_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", READ_ONCE(fast_charge_usb_ma));
}

static ssize_t usb_charge_level_store(struct kobject *kobj,
				      struct kobj_attribute *attr,
				      const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 10, &val))
		return -EINVAL;

	val = clamp(val, FAST_CHARGE_USB_MIN_MA, FAST_CHARGE_USB_MAX_MA);
	WRITE_ONCE(fast_charge_usb_ma, val);
	return count;
}

static ssize_t info_show(struct kobject *kobj,
			 struct kobj_attribute *attr, char *buf)
{
	return scnprintf(
		buf, PAGE_SIZE,
		"force_fast_charge=%d usb_charge_level=%d mA (range %d..%d)\n"
		"Samsung bypass charging: /sys/class/power_supply/battery/batt_slate_mode and store_mode\n",
		READ_ONCE(force_fast_charge),
		READ_ONCE(fast_charge_usb_ma),
		FAST_CHARGE_USB_MIN_MA,
		FAST_CHARGE_USB_MAX_MA);
}

static struct kobj_attribute force_fast_charge_attr =
	__ATTR(force_fast_charge, 0664, force_fast_charge_show,
	       force_fast_charge_store);
static struct kobj_attribute usb_charge_level_attr =
	__ATTR(usb_charge_level, 0664, usb_charge_level_show,
	       usb_charge_level_store);
static struct kobj_attribute info_attr =
	__ATTR(info, 0444, info_show, NULL);

static struct attribute *fast_charge_attrs[] = {
	&force_fast_charge_attr.attr,
	&usb_charge_level_attr.attr,
	&info_attr.attr,
	NULL,
};

static const struct attribute_group fast_charge_attr_group = {
	.attrs = fast_charge_attrs,
};

static struct kobject *fast_charge_kobj;

static int __init force_fast_charge_init(void)
{
	int ret;

	fast_charge_kobj = kobject_create_and_add("fast_charge", kernel_kobj);
	if (!fast_charge_kobj)
		return -ENOMEM;

	ret = sysfs_create_group(fast_charge_kobj, &fast_charge_attr_group);
	if (ret) {
		kobject_put(fast_charge_kobj);
		fast_charge_kobj = NULL;
		return ret;
	}

	pr_info("fast_charge: initialized (default=%d mA, enabled=%d)\n",
		fast_charge_usb_ma, force_fast_charge);
	return 0;
}
late_initcall(force_fast_charge_init);
