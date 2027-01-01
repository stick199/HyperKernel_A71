/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_CPU_INPUT_BOOST_H
#define _LINUX_CPU_INPUT_BOOST_H

#ifdef CONFIG_CPU_INPUT_BOOST
void cpu_input_boost_kick_frame(void);
void cpu_input_boost_kick_wake(void);
#else
static inline void cpu_input_boost_kick_frame(void) {}
static inline void cpu_input_boost_kick_wake(void) {}
#endif

#endif /* _LINUX_CPU_INPUT_BOOST_H */
