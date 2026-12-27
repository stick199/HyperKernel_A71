/*
 * Boeffla generic wakelock blocker driver
 *
 * Exposes /sys/class/misc/boeffla_wakelock_blocker/ for FKM/SmartPack control.
 */

#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/device.h>
#include <linux/sysfs.h>
#include <linux/string.h>
#include <linux/spinlock.h>
#include <linux/slab.h>

#include "boeffla_wl_blocker.h"

#define LENGTH_LIST_WL		1024
#define LENGTH_LIST_WL_SEARCH	(LENGTH_LIST_WL * 2 + 4)

static char list_wl[LENGTH_LIST_WL];
static char list_wl_default[LENGTH_LIST_WL] = LIST_WL_DEFAULT;
static char list_wl_search[LENGTH_LIST_WL_SEARCH];

static bool wl_blocker_active;
static bool wl_blocker_debug;

static DEFINE_SPINLOCK(wl_blocker_lock);

static void build_search_string_locked(void)
{
	int pos = 0;
	bool has_user = list_wl[0] != '\0';
	bool has_def = list_wl_default[0] != '\0';

	list_wl_search[0] = '\0';
	if (!has_user && !has_def) {
		WRITE_ONCE(wl_blocker_active, false);
		return;
	}

	pos += scnprintf(list_wl_search + pos, sizeof(list_wl_search) - pos, ";");
	if (has_user) {
		pos += scnprintf(list_wl_search + pos,
				 sizeof(list_wl_search) - pos, "%s;", list_wl);
	}
	if (has_def) {
		pos += scnprintf(list_wl_search + pos,
				 sizeof(list_wl_search) - pos, "%s;",
				 list_wl_default);
	}
	WRITE_ONCE(wl_blocker_active, pos > 1);
}

static void store_wl_list(char *dst, const char *buf, size_t count)
{
	size_t len = min(count, (size_t)(LENGTH_LIST_WL - 1));
	unsigned long flags;

	while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' ||
			   buf[len - 1] == ' ' || buf[len - 1] == ';'))
		len--;

	spin_lock_irqsave(&wl_blocker_lock, flags);
	memcpy(dst, buf, len);
	dst[len] = '\0';
	build_search_string_locked();
	spin_unlock_irqrestore(&wl_blocker_lock, flags);
}

bool boeffla_wl_check(const char *name)
{
	char needle[68];
	size_t nlen;
	unsigned long flags;
	bool blocked = false;

	if (!READ_ONCE(wl_blocker_active) || !name || !name[0])
		return false;

	nlen = strnlen(name, sizeof(needle) - 3);
	if (nlen >= sizeof(needle) - 3)
		return false;

	needle[0] = ';';
	memcpy(needle + 1, name, nlen);
	needle[nlen + 1] = ';';
	needle[nlen + 2] = '\0';

	spin_lock_irqsave(&wl_blocker_lock, flags);
	if (list_wl_search[0] && strstr(list_wl_search, needle))
		blocked = true;
	spin_unlock_irqrestore(&wl_blocker_lock, flags);

	if (blocked && READ_ONCE(wl_blocker_debug))
		pr_info_ratelimited("boeffla_wl_blocker: blocked '%s'\n", name);

	return blocked;
}

static ssize_t wakelock_blocker_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	unsigned long flags;
	ssize_t ret;

	spin_lock_irqsave(&wl_blocker_lock, flags);
	ret = scnprintf(buf, PAGE_SIZE, "%s\n", list_wl);
	spin_unlock_irqrestore(&wl_blocker_lock, flags);
	return ret;
}

static ssize_t wakelock_blocker_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t count)
{
	store_wl_list(list_wl, buf, count);
	return count;
}

static ssize_t wakelock_blocker_default_show(struct device *dev,
					     struct device_attribute *attr,
					     char *buf)
{
	unsigned long flags;
	ssize_t ret;

	spin_lock_irqsave(&wl_blocker_lock, flags);
	ret = scnprintf(buf, PAGE_SIZE, "%s\n", list_wl_default);
	spin_unlock_irqrestore(&wl_blocker_lock, flags);
	return ret;
}

static ssize_t wakelock_blocker_default_store(struct device *dev,
					      struct device_attribute *attr,
					      const char *buf, size_t count)
{
	store_wl_list(list_wl_default, buf, count);
	return count;
}

static ssize_t version_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%s\n", BOEFFLA_WL_BLOCKER_VERSION);
}

static ssize_t debug_show(struct device *dev,
			  struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%u\n",
			 READ_ONCE(wl_blocker_debug) ? 1 : 0);
}

static ssize_t debug_store(struct device *dev,
			   struct device_attribute *attr,
			   const char *buf, size_t count)
{
	unsigned int val = 0;

	if (kstrtouint(buf, 10, &val))
		return -EINVAL;
	WRITE_ONCE(wl_blocker_debug, val != 0);
	return count;
}

static DEVICE_ATTR_RW(wakelock_blocker);
static DEVICE_ATTR_RW(wakelock_blocker_default);
static DEVICE_ATTR_RO(version);
static DEVICE_ATTR_RW(debug);

static struct attribute *boeffla_wl_attrs[] = {
	&dev_attr_wakelock_blocker.attr,
	&dev_attr_wakelock_blocker_default.attr,
	&dev_attr_version.attr,
	&dev_attr_debug.attr,
	NULL,
};

static const struct attribute_group boeffla_wl_attr_group = {
	.attrs = boeffla_wl_attrs,
};

static struct miscdevice boeffla_wl_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "boeffla_wakelock_blocker",
};

static int __init boeffla_wl_blocker_init(void)
{
	unsigned long flags;
	int ret;

	ret = misc_register(&boeffla_wl_device);
	if (ret) {
		pr_err("boeffla_wl_blocker: misc_register failed (%d)\n", ret);
		return ret;
	}

	ret = sysfs_create_group(&boeffla_wl_device.this_device->kobj,
				 &boeffla_wl_attr_group);
	if (ret) {
		pr_err("boeffla_wl_blocker: sysfs_create_group failed (%d)\n",
		       ret);
		misc_deregister(&boeffla_wl_device);
		return ret;
	}

	spin_lock_irqsave(&wl_blocker_lock, flags);
	build_search_string_locked();
	spin_unlock_irqrestore(&wl_blocker_lock, flags);

	pr_info("boeffla_wl_blocker: initialized v%s\n",
		BOEFFLA_WL_BLOCKER_VERSION);
	return 0;
}
late_initcall(boeffla_wl_blocker_init);
