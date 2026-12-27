/*
 * HyperKernel Qualcomm Sound Control interface (Bolero / WCD937x / TAS2562)
 */

#ifndef _SOUND_HYPER_SOUND_CONTROL_H
#define _SOUND_HYPER_SOUND_CONTROL_H

#include <linux/types.h>

typedef void (*hyper_sc_apply_cb_t)(void);

#ifdef CONFIG_SOUND_CONTROL
void hyper_sc_register_bolero_cb(hyper_sc_apply_cb_t cb);
void hyper_sc_register_spk_cb(hyper_sc_apply_cb_t cb);
int hyper_sc_get_hp_gain_l(void);
int hyper_sc_get_hp_gain_r(void);
int hyper_sc_get_mic_gain(void);
int hyper_sc_get_speaker_gain(void);
bool hyper_sc_high_perf_mode(void);
#else
static inline void hyper_sc_register_bolero_cb(hyper_sc_apply_cb_t cb) {}
static inline void hyper_sc_register_spk_cb(hyper_sc_apply_cb_t cb) {}
static inline int hyper_sc_get_hp_gain_l(void) { return 0; }
static inline int hyper_sc_get_hp_gain_r(void) { return 0; }
static inline int hyper_sc_get_mic_gain(void) { return 0; }
static inline int hyper_sc_get_speaker_gain(void) { return 0; }
static inline bool hyper_sc_high_perf_mode(void) { return false; }
#endif

#endif /* _SOUND_HYPER_SOUND_CONTROL_H */
