/*
 * Boeffla generic wakelock blocker driver
 *
 * Copyright (c) 2017-2026 HyperKernel / stick199
 */

#ifndef _BOEFFLA_WL_BLOCKER_H
#define _BOEFFLA_WL_BLOCKER_H

#define BOEFFLA_WL_BLOCKER_VERSION "1.1.0"

/* Conservative SM7150 default list; never blocks timerfd/alarmtimer/PowerManagerService. */
#define LIST_WL_DEFAULT \
	"qcom_rx_wakelock;wlan;wlan_wow_wl;wlan_extscan_wl;wlan_ipa;netmgr_wl;NETLINK;IPA_WS;qcom_sap_wakelock"

#ifdef CONFIG_BOEFFLA_WL_BLOCKER
bool boeffla_wl_check(const char *name);
#else
static inline bool boeffla_wl_check(const char *name)
{
	return false;
}
#endif

#endif /* _BOEFFLA_WL_BLOCKER_H */
