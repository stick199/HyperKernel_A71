/* Copyright (c) 2018, The Linux Foundation. All rights reserved.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 and
 * only version 2 as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <linux/kernel.h>
#include <linux/regmap.h>
#include "bolero-cdc.h"
#include <sound/hyper_sound_control.h>
#include <linux/mutex.h>
#include "internal.h"

#define REG_BYTES 2
#define VAL_BYTES 1

const u16 macro_id_base_offset[MAX_MACRO] = {
	TX_START_OFFSET,
	RX_START_OFFSET,
	WSA_START_OFFSET,
	VA_START_OFFSET,
};

#ifdef CONFIG_SOUND_CONTROL
struct bolero_sc_entry {
	u16 full_reg;
	u16 macro_id;
	s8 base_val;
	bool seen;
	enum { SC_KIND_HP_L, SC_KIND_HP_R, SC_KIND_MIC } kind;
};

static struct bolero_priv *g_bolero_sc_priv;
static DEFINE_MUTEX(g_bolero_sc_lock);

static struct bolero_sc_entry g_bolero_sc_regs[] = {
	{ BOLERO_CDC_RX_RX0_RX_VOL_CTL, RX_MACRO, 0, false, SC_KIND_HP_L },
	{ BOLERO_CDC_RX_RX1_RX_VOL_CTL, RX_MACRO, 0, false, SC_KIND_HP_R },
	{ BOLERO_CDC_TX0_TX_VOL_CTL, TX_MACRO, 0, false, SC_KIND_MIC },
	{ BOLERO_CDC_TX1_TX_VOL_CTL, TX_MACRO, 0, false, SC_KIND_MIC },
	{ BOLERO_CDC_TX2_TX_VOL_CTL, TX_MACRO, 0, false, SC_KIND_MIC },
	{ BOLERO_CDC_TX3_TX_VOL_CTL, TX_MACRO, 0, false, SC_KIND_MIC },
};

static u8 bolero_sc_calc_val(const struct bolero_sc_entry *e, s8 base_val)
{
	int offset = 0;
	int adj;

	switch (e->kind) {
	case SC_KIND_HP_L:
		offset = hyper_sc_get_hp_gain_l();
		break;
	case SC_KIND_HP_R:
		offset = hyper_sc_get_hp_gain_r();
		break;
	case SC_KIND_MIC:
		offset = hyper_sc_get_mic_gain();
		break;
	}
	adj = clamp((int)base_val + offset, -84, 20);
	return (u8)((s8)adj);
}

static u8 bolero_sc_adjust_reg(u16 full_reg, u8 raw_val)
{
	size_t idx;
	u8 out = raw_val;

	mutex_lock(&g_bolero_sc_lock);
	for (idx = 0; idx < ARRAY_SIZE(g_bolero_sc_regs); idx++) {
		if (g_bolero_sc_regs[idx].full_reg == full_reg) {
			g_bolero_sc_regs[idx].base_val = (s8)raw_val;
			g_bolero_sc_regs[idx].seen = true;
			out = bolero_sc_calc_val(&g_bolero_sc_regs[idx],
						 (s8)raw_val);
			break;
		}
	}
	mutex_unlock(&g_bolero_sc_lock);
	return out;
}

static void bolero_sc_reapply(void)
{
	struct bolero_priv *priv;
	size_t idx;

	mutex_lock(&g_bolero_sc_lock);
	priv = g_bolero_sc_priv;
	if (!priv || !priv->dev_up || !priv->write_dev) {
		mutex_unlock(&g_bolero_sc_lock);
		return;
	}
	mutex_lock(&priv->io_lock);
	for (idx = 0; idx < ARRAY_SIZE(g_bolero_sc_regs); idx++) {
		struct bolero_sc_entry *e = &g_bolero_sc_regs[idx];
		u16 off;
		u8 val;

		if (!e->seen || !priv->macros_supported[e->macro_id])
			continue;
		off = e->full_reg - macro_id_base_offset[e->macro_id];
		val = bolero_sc_calc_val(e, e->base_val);
		priv->write_dev(priv, e->macro_id, off, val);
	}
	mutex_unlock(&priv->io_lock);
	mutex_unlock(&g_bolero_sc_lock);
}

void bolero_sc_set_priv(struct bolero_priv *priv)
{
	mutex_lock(&g_bolero_sc_lock);
	g_bolero_sc_priv = priv;
	mutex_unlock(&g_bolero_sc_lock);

	if (priv)
		hyper_sc_register_bolero_cb(bolero_sc_reapply);
	else
		hyper_sc_register_bolero_cb(NULL);
}
#else
static inline u8 bolero_sc_adjust_reg(u16 full_reg, u8 raw_val)
{
	return raw_val;
}

void bolero_sc_set_priv(struct bolero_priv *priv)
{
}
#endif

int bolero_get_macro_id(bool va_no_dec_flag, u16 reg)
{
	if (reg >= TX_START_OFFSET
		&& reg <= TX_MAX_OFFSET)
		return TX_MACRO;
	if (reg >= RX_START_OFFSET
		&& reg <= RX_MAX_OFFSET)
		return RX_MACRO;
	if (reg >= WSA_START_OFFSET
		&& reg <= WSA_MAX_OFFSET)
		return WSA_MACRO;
	if (!va_no_dec_flag &&
		(reg >= VA_START_OFFSET &&
		reg <= VA_MAX_OFFSET))
		return VA_MACRO;
	if (va_no_dec_flag &&
		(reg >= VA_START_OFFSET &&
		reg <= VA_TOP_MAX_OFFSET))
		return VA_MACRO;

	return -EINVAL;
}

static int regmap_bus_read(void *context, const void *reg, size_t reg_size,
			   void *val, size_t val_size)
{
	struct device *dev = context;
	struct bolero_priv *priv = dev_get_drvdata(dev);
	u16 *reg_p;
	u16 __reg;
	int macro_id, i;
	u8 temp = 0;
	int ret = -EINVAL;

	if (!priv) {
		dev_err(dev, "%s: priv is NULL\n", __func__);
		return ret;
	}
	if (!reg || !val) {
		dev_err(dev, "%s: reg or val is NULL\n", __func__);
		return ret;
	}
	if (reg_size != REG_BYTES) {
		dev_err(dev, "%s: register size %zd bytes, not supported\n",
			__func__, reg_size);
		return ret;
	}

	reg_p = (u16 *)reg;
	macro_id = bolero_get_macro_id(priv->va_without_decimation,
					   reg_p[0]);
	if (macro_id < 0 || !priv->macros_supported[macro_id]) {
		dev_err_ratelimited(dev,
			"%s: Unsupported macro %d or reg 0x%x is invalid\n",
			__func__, macro_id, reg_p[0]);
		return ret;
	}
	mutex_lock(&priv->io_lock);
	for (i = 0; i < val_size; i++) {
		__reg = (reg_p[0] + i * 4) - macro_id_base_offset[macro_id];
		ret = priv->read_dev(priv, macro_id, __reg, &temp);
		if (ret < 0) {
			dev_err_ratelimited(dev,
			"%s: Codec read failed (%d), reg: 0x%x, size:%zd\n",
			__func__, ret, reg_p[0] + i * 4, val_size);
			break;
		}
		((u8 *)val)[i] = temp;
		dev_dbg(dev, "%s: Read 0x%02x from reg 0x%x\n",
			__func__, temp, reg_p[0] + i * 4);
	}
	mutex_unlock(&priv->io_lock);

	return ret;
}

static int regmap_bus_gather_write(void *context,
				   const void *reg, size_t reg_size,
				   const void *val, size_t val_size)
{
	struct device *dev = context;
	struct bolero_priv *priv = dev_get_drvdata(dev);
	u16 *reg_p;
	u16 __reg;
	int macro_id, i;
	int ret = -EINVAL;

	if (!priv) {
		dev_err(dev, "%s: priv is NULL\n", __func__);
		return ret;
	}
	if (!reg || !val) {
		dev_err(dev, "%s: reg or val is NULL\n", __func__);
		return ret;
	}
	if (reg_size != REG_BYTES) {
		dev_err(dev, "%s: register size %zd bytes, not supported\n",
			__func__, reg_size);
		return ret;
	}

	reg_p = (u16 *)reg;
	macro_id = bolero_get_macro_id(priv->va_without_decimation,
					reg_p[0]);
	if (macro_id < 0 || !priv->macros_supported[macro_id]) {
		dev_err_ratelimited(dev,
			"%s: Unsupported macro-id %d or reg 0x%x is invalid\n",
			__func__, macro_id, reg_p[0]);
		return ret;
	}
	mutex_lock(&priv->io_lock);
	for (i = 0; i < val_size; i++) {
		u16 full_reg = reg_p[0] + i * 4;
		u8 adj_val = bolero_sc_adjust_reg(full_reg, ((u8 *)val)[i]);
		__reg = full_reg - macro_id_base_offset[macro_id];
		ret = priv->write_dev(priv, macro_id, __reg, adj_val);
		if (ret < 0) {
			dev_err_ratelimited(dev,
			"%s: Codec write failed (%d), reg:0x%x, size:%zd\n",
			__func__, ret, reg_p[0] + i * 4, val_size);
			break;
		}
		dev_dbg(dev, "Write %02x to reg 0x%x\n", ((u8 *)val)[i],
			reg_p[0] + i * 4);
	}
	mutex_unlock(&priv->io_lock);
	return ret;
}

static int regmap_bus_write(void *context, const void *data, size_t count)
{
	struct device *dev = context;
	struct bolero_priv *priv = dev_get_drvdata(dev);

	if (!priv)
		return -EINVAL;

	if (count < REG_BYTES) {
		dev_err(dev, "%s: count %zd bytes < %d, not supported\n",
			__func__, count, REG_BYTES);
		return -EINVAL;
	}

	return regmap_bus_gather_write(context, data, REG_BYTES,
				       data + REG_BYTES,
				       count - REG_BYTES);
}

static struct regmap_bus regmap_bus_config = {
	.write = regmap_bus_write,
	.gather_write = regmap_bus_gather_write,
	.read = regmap_bus_read,
	.reg_format_endian_default = REGMAP_ENDIAN_NATIVE,
	.val_format_endian_default = REGMAP_ENDIAN_NATIVE,
};

struct regmap *bolero_regmap_init(struct device *dev,
				      const struct regmap_config *config)
{
	return devm_regmap_init(dev, &regmap_bus_config, dev, config);
}
