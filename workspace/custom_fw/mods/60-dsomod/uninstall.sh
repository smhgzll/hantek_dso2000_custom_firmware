# runs on the scope (sourced, cwd = /). Safe to run again after a power cut.
APP=/dso/app/app
if [ -f $APP ]; then
  # dsomod's lines out (every form they had); the new file is synced before
  # it replaces the old one, so a power cut never leaves an empty start script
  grep -vF -e '# dsomod 60-dsomod: keep phoenix from grabbing the keypad (menu hotkey)' \
           -e 'LD_PRELOAD=/usr/lib/dsomod/nograb.so' $APP > $APP.new
  if grep -q '^[^#]*\$APP_REL_NAME *&' $APP.new && sh -n $APP.new; then
    if cmp -s $APP.new $APP; then rm -f $APP.new
    else chmod 755 $APP.new && sync && mv -f $APP.new $APP && sync; fi
  elif [ -s /etc/dsomod/app.orig ]; then
    cp /etc/dsomod/app.orig $APP.new && chmod 755 $APP.new && sync && mv -f $APP.new $APP && sync
  else
    rm -f $APP.new
  fi
fi
umount /dso/app/font/lan_english.so 2>/dev/null     # bound by dsomod-boot when all mods were off
rm -f /usr/bin/dsomod /usr/sbin/dsomod-boot /etc/init.d/S97dsomod.sh /etc/init.d/S04dsomod-boot.sh \
      /etc/init.d/S05dsomod-splash.sh /usr/sbin/dsomod-switch /etc/init.d/S03dsomod-switch.sh
rm -rf /usr/share/dsomod /usr/lib/dsomod
# /etc/dsomod (app.orig, boot state) is removed by the uninstaller itself
sync
