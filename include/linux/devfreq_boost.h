/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_DEVFREQ_BOOST_H
#define _LINUX_DEVFREQ_BOOST_H

struct devfreq;

#ifdef CONFIG_DEVFREQ_BOOST
void devfreq_boost_register_dev(struct devfreq *df);
void devfreq_boost_unregister_dev(struct devfreq *df);
unsigned long devfreq_boost_apply(struct devfreq *df, unsigned long freq);
void devfreq_boost_kick_frame(void);
bool devfreq_boost_is_active(void);
#else
static inline void devfreq_boost_register_dev(struct devfreq *df) {}
static inline void devfreq_boost_unregister_dev(struct devfreq *df) {}
static inline unsigned long devfreq_boost_apply(struct devfreq *df,
						unsigned long freq)
{
	return freq;
}
static inline void devfreq_boost_kick_frame(void) {}
static inline bool devfreq_boost_is_active(void)
{
	return false;
}
#endif

#endif /* _LINUX_DEVFREQ_BOOST_H */
