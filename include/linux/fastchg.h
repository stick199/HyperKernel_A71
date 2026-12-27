/*
 * USB Force Fast Charge interface for Samsung Galaxy A71 (SM-A715F)
 */

#ifndef _LINUX_FASTCHG_H
#define _LINUX_FASTCHG_H

#define FAST_CHARGE_USB_MIN_MA		500
#define FAST_CHARGE_USB_DEFAULT_MA	900
#define FAST_CHARGE_USB_MAX_MA		1500

#ifdef CONFIG_FORCE_FAST_CHARGE
extern int force_fast_charge;
extern int fast_charge_usb_ma;
#endif

#endif /* _LINUX_FASTCHG_H */
