# The UPK update file

The scope installs firmware from a `.upk` file on a USB stick (Utility → Update → Update
Firmware). Hantek's official updates, the community mods and the dsomod packages all use
the same format. This page describes it, and the two tools in `workspace/tools/` that
unpack and build it.

## Layers

A UPK is a tar archive inside a gzip file, encrypted with GnuPG using a fixed passphrase:

```text
dso3kb_<name>.upk              GnuPG symmetric encryption, passphrase "dso3000c"
└── dso3kb.upk.tar.gz          gzip
    └── dso3kb.upk.tar         tar
        └── package/
            ├── Manifest.xml   commands the updater runs
            ├── do_update.sh   the install script
            └── ...            anything the script needs
```

> [!CAUTION]
> The encryption is not a signature. Every scope uses the same passphrase, so anyone can
> build a package, and the scope runs its script as root. Install only packages whose
> `do_update.sh` you have read.

Official packages use these GnuPG settings. `upk_build.sh` uses the same ones:

| Setting | Value |
|---|---|
| Cipher | AES-128, CFB mode, with modification detection (MDC) |
| Key from passphrase | S2K iterated and salted, SHA-1, count 65536 |
| Compression | none (the content is already gzip) |
| File name stored inside | `dso3kb.upk.tar.gz` |

The file name on the stick must start with `dso3kb_` and end in `.upk`.

Some community packages leave out the inner `dso3kb.upk.tar`: the gzip (or a plain tar)
holds `package/` directly. `upk_extract.sh` handles both layouts.

## Manifest.xml

This is the manifest of the official 20250418 release. dsomod copies it unchanged into
every package it builds, and there is no reason to edit it:

```xml
<?xml version="1.0" encoding="utf-8"?>
<manifest factory="yes">
    <Vendor          name="hantek"/>
    <Product         name="DSO"/>
    <Model           name="DSO4000b"/>
    <SoftwaveVersion version="1.0"/>
    <date            value="161203"/>

    <cmd>chmod 777 /dso/var/run/package/do_update.sh</cmd>
    <cmd>/dso/var/run/package/do_update.sh</cmd>
</manifest>
```

`DSO4000b` and `SoftwaveVersion` are written this way in Hantek's own file.

## What the scope does with a package

1. You select the file in Utility → Update → Update Firmware and press Start update.
2. The updater in phoenix (the scope application) decrypts the file and unpacks
   `package/` to `/dso/var/run/package/`. The `.upk`, the decrypted archive, the tar and
   the folder are all on the flash for a moment, so it needs about four times the size of
   the package. Without that room it says `Updated Failed! Error code is -5`, runs nothing
   and leaves its files in `/dso/var/run`; dsomod deletes them at the next start.
3. It runs the `<cmd>` lines of `Manifest.xml` in order. In practice it runs
   `do_update.sh` as root.
4. When the script returns, the updater carries on with its own final steps. These
   include a reset of the scope's settings to factory defaults.

phoenix is still running while `do_update.sh` runs, so the scripts stop it first (see
the example below). dsomod's scripts delete `/dso/var/run` and reboot the scope
themselves at the end (`reboot -f`). Step 4 never runs, so your settings stay.

The official 20250418 `do_update.sh` copies four things: the FPGA bitstream to
`/lib/firmware/psram_board_test.fs.bin`, the help database and the fonts to `/dso/app/`,
and the `root/` tree over `/`. That tree holds the scope application
(`/dso/app/phoenix`), its language and image resources and a library. The package also
carries files the script does not install, such as Hantek's kernel modules.

The same script then runs `/mnt/udisk/do_other_update` if that file is on the stick, so
do not leave a file with that name on a stick you update from.

## Unpacking a package

Host tools: `gpg`, `tar` and `file`.

```sh
workspace/tools/upk_extract.sh dso3kb_20250418.upk /tmp/fw
ls /tmp/fw/package
```

The tool writes `package/` and a small `.upk_info` file (MD5 checksum, size, and which
layout the file had). Treat what you unpack as untrusted: read the scripts, but do not
run them on your PC.

The same steps by hand:

```sh
gpg --batch --pinentry-mode loopback --passphrase dso3000c -o inner.tar.gz -d dso3kb_20250418.upk
mkdir out
tar -xzf inner.tar.gz -C out
tar -xf out/dso3kb.upk.tar -C out
```

To unpack everything you have collected, run `workspace/tools/extract_all.sh`. It scans
`resources/` and writes official releases to `workspace/extracted/official/<date>/` and
community packages to `workspace/extracted/mods/`. It skips files it has already
unpacked and files that are copies of another one. The dsomod build needs
`workspace/extracted/official/20250418/`.

Both tools read the passphrase from the `UPK_PASS` environment variable if it is set.

## Building a package

```sh
mkdir -p mypkg/package
cp workspace/extracted/official/20250418/package/Manifest.xml mypkg/package/
$EDITOR mypkg/package/do_update.sh
sh -n mypkg/package/do_update.sh          # syntax check
workspace/tools/upk_build.sh mypkg dso3kb_mytest.upk
```

`upk_build.sh` needs `package/Manifest.xml` and `package/do_update.sh`. It makes the
script executable, packs the files with owner root and in sorted order, compresses and
encrypts them, and prints the size and MD5 checksum. GnuPG adds a random salt, so two
builds of the same files give different `.upk` files.

To check a package, unpack it again and compare (`scripts/mkpkg.sh` does this for every
dsomod package):

```sh
workspace/tools/upk_extract.sh dso3kb_mytest.upk /tmp/chk
diff -r mypkg/package /tmp/chk/package && echo same
```

## Writing do_update.sh

The script runs as root in BusyBox `sh`. The package is in `/dso/var/run/package`. The
USB stick is mounted at `/mnt/udisk`. A minimal script, based on the dsomod templates in
`workspace/custom_fw/templates/`:

```sh
#!/bin/sh
PKG=/dso/var/run/package
LOG=/tmp/my_update.log

main() {
  echo "Stopping the scope application..."
  touch /tmp/kill_my_daemons
  sleep 2
  /dso/etc/S30dbus stop >/dev/null 2>&1
  pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null

  # your changes, for example:
  cp "$PKG/files/hello" /usr/bin/hello && chmod 755 /usr/bin/hello
  sync
}

main > $LOG 2>&1
mount | grep -q " /mnt/udisk " && cp $LOG /mnt/udisk/my_update.log
cd /
rm -rf /dso/var/run
sync
umount /mnt/udisk 2>/dev/null
reboot -f            # also skips the updater's factory reset
```

The stop sequence is the one DavidAlfa's community packages use. Without it, phoenix may
still be using the files you replace.

Some advice:

- A plain script shows nothing on the screen until the scope reboots. The dsomod
  templates pipe their log into `dsomod showlog`, which draws it on the LCD. Copy that
  pattern if you ship the `dsomod` binary in `package/tools/`.
- Write a log to the stick. It is the only record if something goes wrong.
- Do not write to the boot, DTB or kernel partitions unless you have a tested way back.
  [kernel.md](kernel.md) shows how dsomod does it.
- Try the package in the emulator first ([emulator.md](emulator.md)). It installs
  packages through the scope's own Update menu.

## Packages from other people

Some packages that circulate are not updates but a copy of another scope's `/dso`
partition: their `do_update.sh` deletes `/dso/app`, `/dso/bin`, `/dso/etc`, `/dso/lib`
and `/dso/sbin` and unpacks a `backup.tar.gz` in their place. They replace your scope's
software with someone else's. The dsomod build refuses to use such a package as its base
firmware. Read the script before you install any package.
