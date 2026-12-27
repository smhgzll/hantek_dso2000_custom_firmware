#!/usr/bin/env python3
"""adapter_ids.py > ../../docs/ADAPTER_IDS.md

The USB IDs of every network adapter the packages have a driver for, out of the
module lists that kernel/stage_modules.sh wrote (run "make net-modules" first)."""
import os, re, sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAIN = os.path.join(HERE, 'build/generated/70-network/lib/modules/5.2.0-licheepi-nano/modules.alias')
MORE = os.path.join(HERE, 'build/generated/adapters/usr/share/dsomod-net/adapters/modules.alias')
SKIP = {'uvcvideo', 'dsomod_usbhub'}
WHAT = {   # driver: what it is for; the order of the list
    'ath9k_htc': 'WiFi: Atheros AR9271, AR7010',
    'rt2800usb': 'WiFi: Ralink RT2870, RT3070, RT3370, RT5370, RT5572',
    'mt7601u': 'WiFi: MediaTek MT7601U',
    'r92su': 'WiFi: Realtek RTL8188SU, RTL8191SU, RTL8192SU, RTL8712U',
    'rtl8xxxu': 'WiFi: Realtek RTL8188CU/EU/FU, RTL8192CU/EU/FU, RTL8710BU, RTL8723AU/BU',
    'rtw_8723du': 'WiFi: Realtek RTL8723DU',
    'rtw_8812au': 'WiFi: Realtek RTL8812AU',
    'rtw_8814au': 'WiFi: Realtek RTL8814AU',
    'rtw_8821au': 'WiFi: Realtek RTL8811AU, RTL8821AU',
    'rtw_8821cu': 'WiFi: Realtek RTL8811CU, RTL8821CU',
    'rtw_8822bu': 'WiFi: Realtek RTL8812BU, RTL8822BU',
    'rtw_8822cu': 'WiFi: Realtek RTL8812CU, RTL8822CU',
    'mt76x0u': 'WiFi: MediaTek MT7610U, MT7630U',
    'mt76x2u': 'WiFi: MediaTek MT7612U, MT7632U',
    'mt7921u': 'WiFi 6: MediaTek MT7921AU',
    'r8152': 'Ethernet: Realtek RTL8152, RTL8153, RTL8155, RTL8156, RTL8157',
    'asix': 'Ethernet: ASIX AX88172, AX88178, AX88772',
    'ax88179_178a': 'Ethernet: ASIX AX88179, AX88178A',
    'aqc111': 'Ethernet: Aquantia AQC111, ASIX AQC112',
    'lan78xx': 'Ethernet: Microchip LAN7800, LAN7801, LAN7850',
    'smsc75xx': 'Ethernet: Microchip/SMSC LAN7500, LAN7505',
    'smsc95xx': 'Ethernet: Microchip/SMSC LAN9500, LAN9512, LAN9514, LAN9730',
    'dm9601': 'Ethernet: Davicom DM9601, DM9620, DM9621',
    'mcs7830': 'Ethernet: MosChip MCS7730, MCS7830, MCS7832',
    'sr9700': 'Ethernet: CoreChip SR9700',
    'sr9800': 'Ethernet: CoreChip SR9800',
    'ch9200': 'Ethernet: WCH CH9200',
    'pegasus': 'Ethernet: ADMtek Pegasus',
    'rtl8150': 'Ethernet: Realtek RTL8150',
    'cdc_ether': 'CDC Ethernet with an entry of its own (adapters, docks, mobile modems)',
    'cdc_ncm': 'CDC NCM/MBIM with an entry of its own (mobile modems)',
    'rndis_host': 'RNDIS with an entry of its own',
}
ALIAS = re.compile(r'^alias usb:v([0-9A-F*]{1,4})p([0-9A-F*]{1,4})d\S+ (\S+)')


def ids(path):
    out = {}
    for line in open(path):
        m = ALIAS.match(line)
        if m and m[3] not in SKIP and m[1] != '*' and m[2] != '*':
            out.setdefault(m[3], set()).add('%s:%s' % (m[1].lower(), m[2].lower()))
    return out


main, more = ids(MAIN), ids(MORE)
print('''# USB IDs of the network adapters with a driver

[← Network adapters and phones, step by step](guides/network-adapters.md)

Made by `workspace/custom_fw/scripts/adapter_ids.py` out of the packages' own lists. Search this page for the ID of
your adapter, in small letters, such as `0bda:8174`. How to find the ID:
[step 1 of the guide](guides/network-adapters.md#1-does-your-adapter-have-a-driver).

An ID in this list means that a driver takes the adapter. **It does not mean that somebody has tried it**: on a real
scope only `0cf3:9271` (TP-Link TL-WN722N v1) has been used.

Phones, and adapters that follow a common standard (CDC Ethernet, CDC NCM, RNDIS), are recognised by their kind and
are not listed.
''')
n = 0
for title, own in (('With the main package alone', main), ('With the adapters package', more)):
    print('## %s\n' % title)
    if own is more:
        print('`dso3kb_dsomod_adapters.upk` is needed for these. IDs that the main package knows too are left out.\n')
    rest = sorted(set(own) - set(WHAT))
    for drv in [d for d in WHAT if d in own] + rest:
        s = sorted(own[drv] - (set().union(*main.values()) if own is more else set()))
        if not s:
            continue
        n += len(s)
        print('**%s** (`%s`): %s\n' % (WHAT.get(drv, 'Others'), drv, ' '.join('`%s`' % i for i in s)))
print('%d adapters' % n, file=sys.stderr)
