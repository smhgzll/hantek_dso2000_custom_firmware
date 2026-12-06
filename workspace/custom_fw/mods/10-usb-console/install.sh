# runs on the scope (sourced by do_update.sh). rootfs/ is already copied to /.
grep -q 'ttyGS0' /etc/inittab || \
  echo 'console::respawn:/sbin/getty -L ttyGS0 0 linux' >> /etc/inittab
