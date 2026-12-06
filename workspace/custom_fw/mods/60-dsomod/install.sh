mkdir -p /etc/dsomod
for f in dsomod.conf oc.conf; do
  [ -f /etc/dsomod/$f ] || cp /usr/share/dsomod/defaults/$f /etc/dsomod/$f
done
chmod +x /usr/bin/dsomod /usr/share/dsomod/*.sh /etc/init.d/S97dsomod.sh
# the community overclock mod uses the same registers - never run both
rm -f /etc/init.d/S99overclock.sh /usr/bin/oc_manager
# phoenix (libanolis) grabs the keypad after its first key press, which hides
# every key from the "dsomod watch" hotkey: preload a shim that makes
# EVIOCGRAB a no-op. Guarded by [ -f ], so a missing shim is harmless.
APP=/dso/app/app
M='# dsomod 60-dsomod: keep phoenix from grabbing the keypad (menu hotkey)'
L='[ -f /usr/lib/dsomod/nograb.so ] && export LD_PRELOAD=/usr/lib/dsomod/nograb.so'
chmod 644 /usr/lib/dsomod/nograb.so 2>/dev/null
if [ -f $APP ] && ! grep -qxF "$M" $APP; then
  if grep -qx 'cd \$APP_DIR' $APP; then
    awk -v m="$M" -v l="$L" '$0 == "cd $APP_DIR" && !d { print m; print l; d = 1 } { print }' $APP > $APP.new \
      && chmod 755 $APP.new && mv $APP.new $APP
  else
    echo "    NOTE: $APP has no 'cd \$APP_DIR' line - menu hotkey works only until phoenix's first key"
  fi
fi
true
