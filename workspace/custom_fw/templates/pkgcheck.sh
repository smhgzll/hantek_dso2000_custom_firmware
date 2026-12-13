# @FW_NAME@ package checks, sourced first by every package's do_update.sh
# (docs/RECOVERY.md B9, B14, B15). Needs PKG.
#
# pkg_lock WHO   one package or recovery command at a time. It waits up to
#                10 minutes for one that is running; then it gives up, and
#                the package must change nothing: not even stop the scope
#                application, the other one may need it stopped.
# pkg_board ARGS dsomod preflight ARGS: a suniv DSO2000 with the known flash
#                layout and model, and room on the flash or the stick. Prints
#                what it found; 1 = refused.
# The script inherits phoenix's PATH. A phoenix started from an SSH session has
# dropbear's, which has no sbin: "reboot" at the end of a package was not found
# and the scope stayed at "Rebooting...".
PATH=${PATH:+$PATH:}/sbin:/usr/sbin:/bin:/usr/bin
export PATH

pkg_lock() {
  _pc=/tmp/dsomod_lock.$$      # not /tmp/dsomod_ui: the other package may run it
  cp "$PKG/tools/dsomod" $_pc && chmod +x $_pc || { echo "cannot copy dsomod to /tmp"; return 1; }
  _po=$($_pc lock take "$1" $$ --wait 600); _pr=$?
  rm -f $_pc
  [ $_pr = 0 ] && return 0
  echo "dsomod-package: $1: $(echo "$_po" | tail -1)" > /dev/kmsg 2>/dev/null
  return 1
}

pkg_board() {
  _pc=/tmp/dsomod_pf.$$
  cp "$PKG/tools/dsomod" $_pc && chmod +x $_pc || { echo "REFUSED: cannot copy dsomod to /tmp"; return 1; }
  $_pc preflight "$@"; _pr=$?
  rm -f $_pc
  return $_pr
}
