/*
 * MSM SDE KCAL color calibration driver
 *
 * Exposes both standard Android kernel manager interfaces backed by one state:
 *   - /sys/module/msm_drm/parameters/kcal_{red,green,blue,hue,sat,val,cont}
 *   - /sys/devices/platform/kcal_ctrl.0/{kcal,kcal_min,kcal_enable,kcal_invert,
 *                                        kcal_hue,kcal_sat,kcal_val,kcal_cont}
 */

#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/moduleparam.h>
#include <linux/platform_device.h>
#include <linux/device.h>
#include <linux/sysfs.h>
#include <linux/spinlock.h>
#include <linux/atomic.h>
#include <linux/string.h>

#include "sde_kcal_ctrl.h"

#define KCAL_PCC_UNITY		0x8000U
#define KCAL_PCC_MASK		0x3FFFFU
#define KCAL_RGB_MAX		256U
#define KCAL_RGB_MIN_DEFAULT	35U
#define KCAL_HUE_MAX		1536U
#define KCAL_HSIC_MIN		128U
#define KCAL_HSIC_DEFAULT	255U
#define KCAL_HSIC_MAX		383U

struct sde_kcal_state {
	u32 enable;
	u32 red;
	u32 green;
	u32 blue;
	u32 min;
	u32 invert;
	u32 hue;
	u32 sat;
	u32 val;
	u32 cont;
};

static struct sde_kcal_state kcal_state = {
	.enable = 1,
	.red = KCAL_RGB_MAX,
	.green = KCAL_RGB_MAX,
	.blue = KCAL_RGB_MAX,
	.min = KCAL_RGB_MIN_DEFAULT,
	.invert = 0,
	.hue = 0,
	.sat = KCAL_HSIC_DEFAULT,
	.val = KCAL_HSIC_DEFAULT,
	.cont = KCAL_HSIC_DEFAULT,
};

static DEFINE_SPINLOCK(kcal_lock);
static atomic_t kcal_dirty = ATOMIC_INIT(0);
static struct platform_device *kcal_pdev;

static u32 clamp_channel(u32 v, u32 floor_v)
{
	if (v > KCAL_RGB_MAX)
		v = KCAL_RGB_MAX;
	if (v < floor_v)
		v = floor_v;
	return v;
}

static bool pcc_needed_locked(void)
{
	if (!kcal_state.enable)
		return false;
	return kcal_state.red != KCAL_RGB_MAX ||
	       kcal_state.green != KCAL_RGB_MAX ||
	       kcal_state.blue != KCAL_RGB_MAX ||
	       kcal_state.invert != 0;
}

static bool hsic_needed_locked(void)
{
	if (!kcal_state.enable)
		return false;
	return kcal_state.hue != 0 ||
	       kcal_state.sat != KCAL_HSIC_DEFAULT ||
	       kcal_state.val != KCAL_HSIC_DEFAULT ||
	       kcal_state.cont != KCAL_HSIC_DEFAULT;
}

bool sde_kcal_is_active(void)
{
	unsigned long flags;
	bool active;

	spin_lock_irqsave(&kcal_lock, flags);
	active = pcc_needed_locked() || hsic_needed_locked();
	spin_unlock_irqrestore(&kcal_lock, flags);
	return active;
}

bool sde_kcal_consume_dirty(void)
{
	return atomic_xchg(&kcal_dirty, 0) != 0;
}

void sde_kcal_mark_dirty(void)
{
	atomic_set(&kcal_dirty, 1);
}

static u32 scale_q3_15(u32 coeff, u32 gain_256)
{
	s32 sc;
	s64 res;

	/* Sign-extend 18-bit Q3.15 PCC coefficient */
	coeff &= KCAL_PCC_MASK;
	if (coeff & (1U << 17))
		sc = (s32)(coeff | ~KCAL_PCC_MASK);
	else
		sc = (s32)coeff;

	res = ((s64)sc * (s64)gain_256) / (s64)KCAL_RGB_MAX;
	return ((u32)(s32)res) & KCAL_PCC_MASK;
}

static void scale_pcc_row(struct drm_msm_pcc_coeff *row, u32 gain_256)
{
	row->c = scale_q3_15(row->c, gain_256);
	row->r = scale_q3_15(row->r, gain_256);
	row->g = scale_q3_15(row->g, gain_256);
	row->b = scale_q3_15(row->b, gain_256);
	row->rg = scale_q3_15(row->rg, gain_256);
	row->gb = scale_q3_15(row->gb, gain_256);
	row->rb = scale_q3_15(row->rb, gain_256);
	row->rgb = scale_q3_15(row->rgb, gain_256);
}

static void invert_pcc_row(struct drm_msm_pcc_coeff *row)
{
	s32 neg;

	neg = -((s32)((row->r & (1U << 17)) ? (row->r | ~KCAL_PCC_MASK) : row->r));
	row->r = ((u32)neg) & KCAL_PCC_MASK;
	neg = -((s32)((row->g & (1U << 17)) ? (row->g | ~KCAL_PCC_MASK) : row->g));
	row->g = ((u32)neg) & KCAL_PCC_MASK;
	neg = -((s32)((row->b & (1U << 17)) ? (row->b | ~KCAL_PCC_MASK) : row->b));
	row->b = ((u32)neg) & KCAL_PCC_MASK;
	row->c = 0x7FF8U;
}

void sde_kcal_apply_pcc(struct sde_hw_cp_cfg *hw_cfg,
			struct drm_msm_pcc *out_pcc,
			bool *feature_enabled)
{
	struct sde_kcal_state st;
	unsigned long flags;
	bool active;

	if (!hw_cfg || !out_pcc || !feature_enabled)
		return;

	spin_lock_irqsave(&kcal_lock, flags);
	st = kcal_state;
	active = pcc_needed_locked();
	spin_unlock_irqrestore(&kcal_lock, flags);

	if (!active)
		return;

	if (hw_cfg->payload && hw_cfg->len == sizeof(*out_pcc)) {
		memcpy(out_pcc, hw_cfg->payload, sizeof(*out_pcc));
	} else {
		memset(out_pcc, 0, sizeof(*out_pcc));
		out_pcc->r.r = KCAL_PCC_UNITY;
		out_pcc->g.g = KCAL_PCC_UNITY;
		out_pcc->b.b = KCAL_PCC_UNITY;
	}

	scale_pcc_row(&out_pcc->r, clamp_channel(st.red, st.min));
	scale_pcc_row(&out_pcc->g, clamp_channel(st.green, st.min));
	scale_pcc_row(&out_pcc->b, clamp_channel(st.blue, st.min));

	if (st.invert) {
		invert_pcc_row(&out_pcc->r);
		invert_pcc_row(&out_pcc->g);
		invert_pcc_row(&out_pcc->b);
	}

	hw_cfg->payload = out_pcc;
	hw_cfg->len = sizeof(*out_pcc);
	*feature_enabled = true;
}

void sde_kcal_apply_hsic(struct sde_hw_cp_cfg *hw_cfg,
			 struct drm_msm_pa_hsic *out_hsic,
			 bool *feature_enabled)
{
	struct sde_kcal_state st;
	unsigned long flags;
	bool active;

	if (!hw_cfg || !out_hsic || !feature_enabled)
		return;

	spin_lock_irqsave(&kcal_lock, flags);
	st = kcal_state;
	active = hsic_needed_locked();
	spin_unlock_irqrestore(&kcal_lock, flags);

	if (!active)
		return;

	if (hw_cfg->payload && hw_cfg->len == sizeof(*out_hsic))
		memcpy(out_hsic, hw_cfg->payload, sizeof(*out_hsic));
	else
		memset(out_hsic, 0, sizeof(*out_hsic));

	if (st.hue != 0) {
		out_hsic->flags |= PA_HSIC_HUE_ENABLE;
		out_hsic->hue = st.hue & 0xFFFU;
	}
	if (st.sat != KCAL_HSIC_DEFAULT) {
		out_hsic->flags |= PA_HSIC_SAT_ENABLE;
		out_hsic->saturation = ((u32)((s32)st.sat - (s32)KCAL_HSIC_DEFAULT)) & 0xFFFFU;
	}
	if (st.val != KCAL_HSIC_DEFAULT) {
		out_hsic->flags |= PA_HSIC_VAL_ENABLE;
		out_hsic->value = ((u32)((s32)st.val - (s32)KCAL_HSIC_DEFAULT)) & 0xFFU;
	}
	if (st.cont != KCAL_HSIC_DEFAULT) {
		out_hsic->flags |= PA_HSIC_CONT_ENABLE;
		out_hsic->contrast = ((u32)((s32)st.cont - (s32)KCAL_HSIC_DEFAULT)) & 0xFFU;
	}

	hw_cfg->payload = out_hsic;
	hw_cfg->len = sizeof(*out_hsic);
	*feature_enabled = true;
}

/* ---- msm_drm module parameter interface ---- */

static int kcal_param_set_u32(const char *val, const struct kernel_param *kp,
			      u32 lo, u32 hi)
{
	u32 parsed = 0;
	unsigned long flags;
	int ret;

	ret = kstrtou32(val, 10, &parsed);
	if (ret)
		return ret;
	parsed = clamp(parsed, lo, hi);

	spin_lock_irqsave(&kcal_lock, flags);
	*((u32 *)kp->arg) = parsed;
	spin_unlock_irqrestore(&kcal_lock, flags);
	sde_kcal_mark_dirty();
	return 0;
}

static int kcal_param_get_u32(char *buf, const struct kernel_param *kp)
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&kcal_lock, flags);
	v = *((u32 *)kp->arg);
	spin_unlock_irqrestore(&kcal_lock, flags);
	return scnprintf(buf, PAGE_SIZE, "%u\n", v);
}

static int kcal_set_rgb(const char *val, const struct kernel_param *kp)
{
	u32 floor_v;
	unsigned long flags;

	spin_lock_irqsave(&kcal_lock, flags);
	floor_v = kcal_state.min;
	spin_unlock_irqrestore(&kcal_lock, flags);
	return kcal_param_set_u32(val, kp, floor_v, KCAL_RGB_MAX);
}

static int kcal_set_hue(const char *val, const struct kernel_param *kp)
{
	return kcal_param_set_u32(val, kp, 0, KCAL_HUE_MAX);
}

static int kcal_set_hsic(const char *val, const struct kernel_param *kp)
{
	return kcal_param_set_u32(val, kp, KCAL_HSIC_MIN, KCAL_HSIC_MAX);
}

static const struct kernel_param_ops kcal_rgb_ops = {
	.set = kcal_set_rgb,
	.get = kcal_param_get_u32,
};

static const struct kernel_param_ops kcal_hue_ops = {
	.set = kcal_set_hue,
	.get = kcal_param_get_u32,
};

static const struct kernel_param_ops kcal_hsic_ops = {
	.set = kcal_set_hsic,
	.get = kcal_param_get_u32,
};

module_param_cb(kcal_red, &kcal_rgb_ops, &kcal_state.red, 0644);
module_param_cb(kcal_green, &kcal_rgb_ops, &kcal_state.green, 0644);
module_param_cb(kcal_blue, &kcal_rgb_ops, &kcal_state.blue, 0644);
module_param_cb(kcal_hue, &kcal_hue_ops, &kcal_state.hue, 0644);
module_param_cb(kcal_sat, &kcal_hsic_ops, &kcal_state.sat, 0644);
module_param_cb(kcal_val, &kcal_hsic_ops, &kcal_state.val, 0644);
module_param_cb(kcal_cont, &kcal_hsic_ops, &kcal_state.cont, 0644);

/* ---- /sys/devices/platform/kcal_ctrl.0/ sysfs interface ---- */

static ssize_t kcal_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	unsigned long flags;
	u32 r, g, b;

	spin_lock_irqsave(&kcal_lock, flags);
	r = kcal_state.red;
	g = kcal_state.green;
	b = kcal_state.blue;
	spin_unlock_irqrestore(&kcal_lock, flags);
	return scnprintf(buf, PAGE_SIZE, "%u %u %u\n", r, g, b);
}

static ssize_t kcal_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	u32 r = 0, g = 0, b = 0;
	unsigned long flags;

	if (sscanf(buf, "%u %u %u", &r, &g, &b) != 3)
		return -EINVAL;

	spin_lock_irqsave(&kcal_lock, flags);
	kcal_state.red = clamp_channel(r, kcal_state.min);
	kcal_state.green = clamp_channel(g, kcal_state.min);
	kcal_state.blue = clamp_channel(b, kcal_state.min);
	spin_unlock_irqrestore(&kcal_lock, flags);
	sde_kcal_mark_dirty();
	return count;
}

#define KCAL_U32_ATTR(_name, _field, _lo, _hi)				\
static ssize_t _name##_show(struct device *dev,				\
			    struct device_attribute *attr, char *buf)	\
{									\
	unsigned long flags;						\
	u32 v;								\
	spin_lock_irqsave(&kcal_lock, flags);				\
	v = kcal_state._field;						\
	spin_unlock_irqrestore(&kcal_lock, flags);			\
	return scnprintf(buf, PAGE_SIZE, "%u\n", v);			\
}									\
static ssize_t _name##_store(struct device *dev,			\
			     struct device_attribute *attr,		\
			     const char *buf, size_t count)		\
{									\
	u32 v = 0;							\
	unsigned long flags;						\
	if (kstrtou32(buf, 10, &v))					\
		return -EINVAL;						\
	v = clamp(v, (u32)(_lo), (u32)(_hi));				\
	spin_lock_irqsave(&kcal_lock, flags);				\
	kcal_state._field = v;						\
	spin_unlock_irqrestore(&kcal_lock, flags);			\
	sde_kcal_mark_dirty();						\
	return count;							\
}									\
static DEVICE_ATTR_RW(_name)

static DEVICE_ATTR_RW(kcal);
KCAL_U32_ATTR(kcal_min, min, 0, KCAL_RGB_MAX);
KCAL_U32_ATTR(kcal_enable, enable, 0, 1);
KCAL_U32_ATTR(kcal_invert, invert, 0, 1);
KCAL_U32_ATTR(kcal_hue, hue, 0, KCAL_HUE_MAX);
KCAL_U32_ATTR(kcal_sat, sat, KCAL_HSIC_MIN, KCAL_HSIC_MAX);
KCAL_U32_ATTR(kcal_val, val, KCAL_HSIC_MIN, KCAL_HSIC_MAX);
KCAL_U32_ATTR(kcal_cont, cont, KCAL_HSIC_MIN, KCAL_HSIC_MAX);

static struct attribute *kcal_attrs[] = {
	&dev_attr_kcal.attr,
	&dev_attr_kcal_min.attr,
	&dev_attr_kcal_enable.attr,
	&dev_attr_kcal_invert.attr,
	&dev_attr_kcal_hue.attr,
	&dev_attr_kcal_sat.attr,
	&dev_attr_kcal_val.attr,
	&dev_attr_kcal_cont.attr,
	NULL,
};

static const struct attribute_group kcal_attr_group = {
	.attrs = kcal_attrs,
};

static int __init sde_kcal_ctrl_init(void)
{
	int ret;

	kcal_pdev = platform_device_register_simple("kcal_ctrl", 0, NULL, 0);
	if (IS_ERR(kcal_pdev)) {
		ret = PTR_ERR(kcal_pdev);
		kcal_pdev = NULL;
		return ret;
	}

	ret = sysfs_create_group(&kcal_pdev->dev.kobj, &kcal_attr_group);
	if (ret) {
		platform_device_unregister(kcal_pdev);
		kcal_pdev = NULL;
		return ret;
	}

	pr_info("sde_kcal_ctrl: initialized (/sys/devices/platform/kcal_ctrl.0)\n");
	return 0;
}
late_initcall(sde_kcal_ctrl_init);
