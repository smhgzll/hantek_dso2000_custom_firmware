# runs BEFORE rootfs/ is copied: keep the stock font for the uninstaller
# (synced before the rename: the copy is the only stock font left once the
# mod's font is unpacked)
F=/dso/app/font/lan_english.so
[ -s $F.dsomod_bak ] || { cp -p $F $F.dsomod_bak.new && sync && mv -f $F.dsomod_bak.new $F.dsomod_bak && sync; }
