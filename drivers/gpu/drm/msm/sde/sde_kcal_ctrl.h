/*
 * MSM SDE KCAL color calibration control
 */

#ifndef _SDE_KCAL_CTRL_H
#define _SDE_KCAL_CTRL_H

#include <linux/types.h>
#include <drm/msm_drm_pp.h>
#include "sde_hw_mdss.h"

#ifdef CONFIG_DRM_MSM_KCAL_CTRL
bool sde_kcal_is_active(void);
bool sde_kcal_consume_dirty(void);
void sde_kcal_mark_dirty(void);
void sde_kcal_apply_pcc(struct sde_hw_cp_cfg *hw_cfg,
			struct drm_msm_pcc *out_pcc,
			bool *feature_enabled);
void sde_kcal_apply_hsic(struct sde_hw_cp_cfg *hw_cfg,
			 struct drm_msm_pa_hsic *out_hsic,
			 bool *feature_enabled);
#else
static inline bool sde_kcal_is_active(void) { return false; }
static inline bool sde_kcal_consume_dirty(void) { return false; }
static inline void sde_kcal_mark_dirty(void) {}
static inline void sde_kcal_apply_pcc(struct sde_hw_cp_cfg *hw_cfg,
				      struct drm_msm_pcc *out_pcc,
				      bool *feature_enabled) {}
static inline void sde_kcal_apply_hsic(struct sde_hw_cp_cfg *hw_cfg,
				       struct drm_msm_pa_hsic *out_hsic,
				       bool *feature_enabled) {}
#endif

#endif /* _SDE_KCAL_CTRL_H */
