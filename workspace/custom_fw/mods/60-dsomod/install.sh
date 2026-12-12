# runs on the scope (sourced by do_update.sh, cwd = this mod's package dir);
# rootfs/ is already in place. Safe to run again after a power cut.
mkdir -p /etc/dsomod
# settings: only when missing, and never left empty (write, sync, rename)
for f in dsomod.conf oc.conf; do
  if [ ! -s /etc/dsomod/$f ]; then
    cp /usr/share/dsomod/defaults/$f /etc/dsomod/$f.new && sync && mv -f /etc/dsomod/$f.new /etc/dsomod/$f
  fi
done
# up to 0.10 leaving the dsomod menu always rebooted, and that was in the file by
# default: it becomes auto, once (the old comment line goes with it)
if grep -q '^# ---- what to do when leaving the menu: reboot | restart' /etc/dsomod/dsomod.conf 2>/dev/null; then
  sed -e 's/^# ---- what to do when leaving the menu: reboot | restart.*/# ---- leaving the dsomod menu: auto | reboot | restart (never a reboot) ----/' \
      -e 's/^EXIT_ACTION=reboot$/EXIT_ACTION=auto/' /etc/dsomod/dsomod.conf > /etc/dsomod/dsomod.conf.new \
    && sync && [ -s /etc/dsomod/dsomod.conf.new ] && mv -f /etc/dsomod/dsomod.conf.new /etc/dsomod/dsomod.conf
fi
chmod +x /usr/bin/dsomod /usr/sbin/dsomod-boot /usr/share/dsomod/*.sh /etc/init.d/S97dsomod.sh \
         /etc/init.d/S04dsomod-boot.sh 2>/dev/null
# the community overclock mod uses the same registers - never run both
rm -f /etc/init.d/S99overclock.sh /usr/bin/oc_manager
# phoenix (libanolis) grabs the keypad after its first key press, which hides
# every key from the "dsomod watch" hotkey: preload a shim that makes
# EVIOCGRAB a no-op. Guarded by [ -f ], so a missing shim is harmless, and
# off in safe mode (/tmp/dsomod-safeboot, dsomod-boot).
APP=/dso/app/app
M='# dsomod 60-dsomod: keep phoenix from grabbing the keypad (menu hotkey)'
L='[ -f /usr/lib/dsomod/nograb.so ] && [ ! -f /tmp/dsomod-safeboot ] && export LD_PRELOAD=/usr/lib/dsomod/nograb.so'
chmod 644 /usr/lib/dsomod/nograb.so 2>/dev/null
# whole: the line that starts phoenix is there and the script parses
app_runs() { grep -q '^[^#]*\$APP_REL_NAME *&' "$1" 2>/dev/null && sh -n "$1" 2>/dev/null; }
if [ -f $APP ] && app_runs $APP; then
  # the stock script without dsomod's lines: dsomod-boot puts it back if
  # /dso/app/app is ever found empty or cut short
  if [ ! -s /etc/dsomod/app.orig ]; then
    grep -vF -e "$M" -e 'LD_PRELOAD=/usr/lib/dsomod/nograb.so' $APP > /etc/dsomod/app.orig.new \
      && sync && mv -f /etc/dsomod/app.orig.new /etc/dsomod/app.orig
  fi
  if grep -qx 'cd \$APP_DIR' $APP; then
    # old and new forms of dsomod's lines out, the current one in, before "cd $APP_DIR"
    grep -vF -e "$M" -e 'LD_PRELOAD=/usr/lib/dsomod/nograb.so' $APP \
      | awk -v m="$M" -v l="$L" '$0 == "cd $APP_DIR" && !d { print m; print l; d = 1 } { print }' > $APP.new
    if grep -qxF "$L" $APP.new && app_runs $APP.new; then
      if cmp -s $APP.new $APP; then rm -f $APP.new
      else chmod 755 $APP.new && sync && mv -f $APP.new $APP && sync; fi
    else
      rm -f $APP.new
      echo "    NOTE: could not edit $APP - left as it was"
    fi
  else
    echo "    NOTE: $APP has no 'cd \$APP_DIR' line - menu hotkey works only until phoenix's first key"
  fi
fi
true
