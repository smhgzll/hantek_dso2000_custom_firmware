# an empty copy (cut short by a power cut) is not put back
[ -s /dso/app/font/lan_english.so.dsomod_bak ] && sync && mv -f /dso/app/font/lan_english.so.dsomod_bak /dso/app/font/lan_english.so && sync
