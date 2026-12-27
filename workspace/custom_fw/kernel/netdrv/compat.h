/* wifi_compat.h - what the newer network drivers expect and Linux 5.2 does
 * not have. Included before every file of them (Kbuild: -include).
 * COMPAT_MAC80211: the driver sits on mac80211. */
#ifndef DSOMOD_WIFI_COMPAT_H
#define DSOMOD_WIFI_COMPAT_H
#include <linux/kernel.h>
#include <linux/bitfield.h>
#include <linux/leds.h>
#include <linux/skbuff.h>
#include <linux/property.h>
#include <linux/usb.h>

#ifndef fallthrough
#define fallthrough do {} while (0)     /* fallthrough */
#endif

/* 5.4: the queue's length without its lock */
static inline __u32 skb_queue_len_lockless(const struct sk_buff_head *list)
{
	return READ_ONCE(list->qlen);
}

#ifdef COMPAT_MAC80211
#include <net/mac80211.h>

/* 5.7: a null data frame, with or without QoS */
static inline bool ieee80211_is_any_nullfunc(__le16 fc)
{
	return ieee80211_is_nullfunc(fc) || ieee80211_is_qos_nullfunc(fc);
}

/* 6.8: frees the frames of a driver's own queue */
static inline void ieee80211_purge_tx_queue(struct ieee80211_hw *hw,
					    struct sk_buff_head *skbs)
{
	struct sk_buff *skb;

	while ((skb = __skb_dequeue(skbs)))
		ieee80211_free_txskb(hw, skb);
}
#endif

#endif
