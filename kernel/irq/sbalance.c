// SPDX-License-Identifier: GPL-2.0
/*
 * Lightweight in-kernel IRQ balancer for SMP Snapdragon 4.14.
 * Moves busy non-pinned IRQs off overloaded CPUs onto less busy online CPUs,
 * skipping per-CPU, NO_BALANCING, GPU (kgsl), touch, PMIC, and timer IRQs.
 */
#define pr_fmt(fmt) "sbalance: " fmt

#include <linux/cpu.h>
#include <linux/cpumask.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdesc.h>
#include <linux/kernel_stat.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/workqueue.h>

#include "internals.h"

#define SBALANCE_INTERVAL_MS 3000
#define SBALANCE_MIN_DELTA   64

static bool enabled = true;
module_param(enabled, bool, 0644);

static unsigned int *prev_irq_counts;
static int max_tracked_irqs;
static struct delayed_work sbalance_dwork;

static bool irq_is_excluded(const char *name)
{
	if (!name)
		return true;
	if (strnstr(name, "kgsl", 64) ||
	    strnstr(name, "touch", 64) ||
	    strnstr(name, "ist40", 64) ||
	    strnstr(name, "sec_ts", 64) ||
	    strnstr(name, "melfas", 64) ||
	    strnstr(name, "s2mu", 64) ||
	    strnstr(name, "arch_timer", 64) ||
	    strnstr(name, "IPI", 64))
		return true;
	return false;
}

static void sbalance_work_fn(struct work_struct *work)
{
	unsigned int cpu_load[NR_CPUS];
	int cpu, irq, best_cpu;
	unsigned int best_load;

	if (!enabled || !prev_irq_counts)
		goto reschedule;

	memset(cpu_load, 0, sizeof(cpu_load));

	for (irq = 1; irq < max_tracked_irqs; irq++) {
		struct irq_desc *desc;
		unsigned int total = 0, delta;
		const char *name;
		bool skip;

		desc = irq_to_desc(irq);
		if (!desc || !desc->action || !desc->irq_data.chip ||
		    !desc->irq_data.chip->irq_set_affinity)
			continue;

		skip = irq_settings_is_per_cpu(desc) ||
		       irq_settings_is_per_cpu_devid(desc) ||
		       irq_settings_has_no_balance_set(desc);
		name = desc->action->name;
		if (skip || irq_is_excluded(name))
			continue;

		for_each_online_cpu(cpu)
			total += kstat_irqs_cpu(irq, cpu);

		delta = total - prev_irq_counts[irq];
		prev_irq_counts[irq] = total;

		if (delta < SBALANCE_MIN_DELTA)
			continue;

		best_cpu = -1;
		best_load = UINT_MAX;
		for_each_online_cpu(cpu) {
			if (cpu_load[cpu] < best_load) {
				best_load = cpu_load[cpu];
				best_cpu = cpu;
			}
		}

		if (best_cpu >= 0) {
			cpu_load[best_cpu] += delta;
			irq_set_affinity(irq, cpumask_of(best_cpu));
		}
	}

reschedule:
	schedule_delayed_work(&sbalance_dwork,
			      msecs_to_jiffies(SBALANCE_INTERVAL_MS));
}

static int __init sbalance_init(void)
{
	max_tracked_irqs = min_t(int, nr_irqs, 1024);
	prev_irq_counts = kcalloc(max_tracked_irqs, sizeof(unsigned int),
				  GFP_KERNEL);
	if (!prev_irq_counts)
		return -ENOMEM;

	INIT_DELAYED_WORK(&sbalance_dwork, sbalance_work_fn);
	schedule_delayed_work(&sbalance_dwork,
			      msecs_to_jiffies(SBALANCE_INTERVAL_MS * 2));
	pr_info("initialized (tracking %d IRQs, interval=%d ms)\n",
		max_tracked_irqs, SBALANCE_INTERVAL_MS);
	return 0;
}
late_initcall(sbalance_init);
