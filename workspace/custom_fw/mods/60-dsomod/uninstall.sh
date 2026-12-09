APP=/dso/app/app
if [ -f $APP ]; then
  grep -vxF -e '# dsomod 60-dsomod: keep phoenix from grabbing the keypad (menu hotkey)' \
            -e '[ -f /usr/lib/dsomod/nograb.so ] && export LD_PRELOAD=/usr/lib/dsomod/nograb.so' $APP > $APP.new \
    && chmod 755 $APP.new && mv $APP.new $APP
fi
rm -f /usr/bin/dsomod /etc/init.d/S97dsomod.sh /etc/init.d/S05dsomod-splash.sh
rm -rf /usr/share/dsomod /usr/lib/dsomod
# /etc/dsomod is removed by the uninstaller itself
