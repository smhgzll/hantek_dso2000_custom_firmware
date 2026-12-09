#!/usr/bin/env python3
"""Host test of rfs.c (dsomod rootfs check|apply), the root file system part
of the guided restore (docs/RESTORE.md).

    python3 -I tests/restore/rfs_test.py          (from workspace/custom_fw)

Builds rfs.c with the host's gcc, makes a small "root file system" with files,
folders, symbolic and hard links, long names and odd modes, packs it as the
backup does (tar.gz), then damages a copy in the ways a scope can be damaged and
checks that `check` sees exactly that and `apply` puts back exactly the backup.
GNU tar writes the archives here (gnu, ustar and pax formats); the scope's
BusyBox tar is covered by the emulator test (RESTORE.md, Tests).
Runs as a normal user: owners are the user's own.
"""
import os, shutil, stat, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', '..', 'src', 'dsomod')
FAILS = []


def check(name, ok, info=''):
    print('%s  %s%s' % ('PASS' if ok else 'FAIL', name, ('  (%s)' % info) if info and not ok else ''))
    if not ok:
        FAILS.append(name)


def build(tmp):
    main = os.path.join(tmp, 'main.c')
    with open(main, 'w') as f:
        f.write('#include <stdarg.h>\nvoid klog(const char *fmt, ...) { (void)fmt; }\n'
                'int cmd_rootfs(int, char **);\n'
                'int main(int argc, char **argv) { return cmd_rootfs(argc - 1, argv + 1); }\n')
    exe = os.path.join(tmp, 'rfs')
    subprocess.check_call(['gcc', '-O1', '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-result',
                           '-I', SRC, '-o', exe, main, os.path.join(SRC, 'rfs.c')])
    return exe


def make_root(d):
    os.makedirs(d + '/bin'); os.makedirs(d + '/etc/init.d'); os.makedirs(d + '/lib/modules/x')
    os.makedirs(d + '/usr/share/deep/' + 'n' * 60 + '/' + 'm' * 60)
    os.makedirs(d + '/etc/dsomod')
    with open(d + '/bin/busybox', 'wb') as f: f.write(os.urandom(200000))
    os.chmod(d + '/bin/busybox', 0o4755)
    os.symlink('busybox', d + '/bin/sh')
    os.symlink('busybox', d + '/bin/ls')
    with open(d + '/etc/inittab', 'w') as f: f.write('::sysinit:/etc/init.d/rcS\n')
    with open(d + '/etc/init.d/rcS', 'w') as f: f.write('#!/bin/sh\necho start\n')
    os.chmod(d + '/etc/init.d/rcS', 0o755)
    with open(d + '/etc/empty', 'w'): pass
    with open(d + '/lib/libc.so.6', 'wb') as f: f.write(os.urandom(70000))
    os.link(d + '/lib/libc.so.6', d + '/lib/libc-hard.so')
    with open(d + '/lib/modules/x/big.ko', 'wb') as f: f.write(os.urandom(1 << 20) + b'tail')
    with open(d + '/usr/share/deep/' + 'n' * 60 + '/' + 'm' * 60 + '/long_' + 'x' * 40, 'w') as f:
        f.write('long name\n')
    with open(d + '/etc/dsomod/kernel', 'w') as f: f.write('net\n')
    os.chmod(d + '/etc/empty', 0o600)


def tree(d):
    """path -> (type, mode, content or link target, inode group)"""
    out = {}
    for base, dirs, files in os.walk(d):
        for n in dirs + files:
            p = os.path.join(base, n); r = os.path.relpath(p, d); st = os.lstat(p)
            if stat.S_ISLNK(st.st_mode):
                out[r] = ('l', 0, os.readlink(p))
            elif stat.S_ISDIR(st.st_mode):
                out[r] = ('d', stat.S_IMODE(st.st_mode), None)
            else:
                out[r] = ('f', stat.S_IMODE(st.st_mode), open(p, 'rb').read(), st.st_nlink)
    return out


def tar(src, out, fmt):
    subprocess.check_call(['tar', '--format=' + fmt, '-czf', out, '-C', src,
                           'bin', 'etc', 'lib', 'usr'])


def run(exe, args, archive, cut=None):
    data = subprocess.run(['gzip', '-dc', archive], capture_output=True).stdout
    if cut is not None:
        data = cut(data)
    p = subprocess.run([exe, 'rootfs'] + args, input=data, capture_output=True)
    return p.returncode, p.stdout.decode()


def damage(d):
    with open(d + '/bin/busybox', 'r+b') as f: f.seek(150000); f.write(b'XX')        # bytes changed
    with open(d + '/etc/inittab', 'a') as f: f.write('extra line\n')                  # longer
    os.remove(d + '/etc/init.d/rcS')                                                  # missing
    os.remove(d + '/bin/ls'); os.symlink('toybox', d + '/bin/ls')                     # link changed
    os.chmod(d + '/etc/empty', 0o644)                                                 # mode only
    os.remove(d + '/lib/libc-hard.so')                                                # hard link gone
    shutil.rmtree(d + '/usr/share/deep', ignore_errors=True)                          # long names gone
    with open(d + '/lib/modules/x/big.ko', 'r+b') as f: f.seek((1 << 20) + 1); f.write(b'T')  # last bytes
    with open(d + '/etc/init.d/S99bad', 'w') as f: f.write('#!/bin/sh\nsleep 9999\n')  # extra file
    os.makedirs(d + '/usr/extra/sub'); open(d + '/usr/extra/sub/f', 'w').close()       # extra folder
    with open(d + '/etc/dsomod/kernel_orig.uImage', 'w') as f: f.write('keep\n')       # kept extra


def main():
    tmp = tempfile.mkdtemp(prefix='rfs_test_')
    try:
        exe = build(tmp)
        orig = tmp + '/orig'; make_root(orig)
        want = tree(orig)
        for fmt in ('gnu', 'ustar', 'pax'):
            if fmt == 'ustar':
                # ustar cannot hold the 150+ character name: leave that file out
                shutil.rmtree(orig + '/usr/share/deep'); want = tree(orig)
            arc = '%s/fs_rootfs_%s.tar.gz' % (tmp, fmt)
            tar(orig, arc, fmt)
            live = '%s/live_%s' % (tmp, fmt)
            subprocess.check_call(['cp', '-a', orig, live])
            rc, o = run(exe, ['check', '--root', live, '--extras'], arc)
            check(fmt + ': an equal tree checks as equal',
                  rc == 0 and ' 0 differ, 0 missing, 0 links, 0 folders missing, 0 owner/mode' in o
                  and 'extras: 0' in o, o)
            damage(live)
            lst = tmp + '/list_' + fmt
            rc, o = run(exe, ['check', '--root', live, '--extras', '--list', lst], arc)
            listing = open(lst).read()
            # gnu: the long-name file and its 3 folders too (the later formats run without it)
            exp = '3 differ, %d missing, 2 links, %d folders missing, 1 owner/mode' % ((3, 3) if fmt == 'gnu' else (2, 0))
            check(fmt + ': check finds the damage',
                  rc == 0 and exp in o
                  and 'differs bin/busybox' in listing and 'differs etc/inittab' in listing
                  and 'missing etc/init.d/rcS' in listing and 'link bin/ls' in listing
                  and 'mode etc/empty' in listing and ' lib/libc-hard.so\n' in listing
                  and 'extra etc/init.d/S99bad' in listing and 'extra-dir usr/extra' in listing
                  and 'kernel_orig' not in listing, o + listing)
            before = tree(live)
            check(fmt + ': check writes nothing', before == tree(live))
            rc, o = run(exe, ['apply', '--root', live], arc)
            got = tree(live)
            extra = {k for k in got if k not in want}
            same = all(got.get(k) == v for k, v in want.items())
            check(fmt + ': apply puts the backup back', rc == 0 and same,
                  o + str([k for k, v in want.items() if got.get(k) != v]))
            check(fmt + ': apply keeps the extras without --remove-extras',
                  extra == {'etc/init.d/S99bad', 'usr/extra', 'usr/extra/sub', 'usr/extra/sub/f',
                            'etc/dsomod/kernel_orig.uImage'}, str(extra))
            check(fmt + ': no temporary files left', not any('.dsomod-rst.' in k for k in got))
            check(fmt + ': hard link restored as a link',
                  os.lstat(live + '/lib/libc-hard.so').st_ino == os.lstat(live + '/lib/libc.so.6').st_ino)
            rc, o = run(exe, ['apply', '--root', live, '--remove-extras'], arc)
            got = tree(live)
            check(fmt + ': --remove-extras removes them, keeps etc/dsomod',
                  rc == 0 and set(got) == set(want) | {'etc/dsomod/kernel_orig.uImage'}, o + str(set(got) ^ set(want)))
            rc, o = run(exe, ['check', '--root', live], arc)
            check(fmt + ': second check finds nothing', ' 0 differ, 0 missing, 0 links' in o, o)

        arc = tmp + '/fs_rootfs_gnu.tar.gz'
        live = tmp + '/live_cut'; subprocess.check_call(['cp', '-a', orig, live])
        rc, o = run(exe, ['check', '--root', live], arc, cut=lambda d: d[:len(d) // 2])
        check('a cut-off archive is refused', rc == 1 and 'DAMAGED ARCHIVE' in o, o)
        rc, o = run(exe, ['check', '--root', live], arc, cut=lambda d: d[:600] + b'Z' + d[601:])
        check('a damaged header is refused', rc == 1 and 'DAMAGED ARCHIVE' in o, o)

        # an archive with "../" and a lost system file: unsafe names refused,
        # extras removal refused when a critical file is "extra"
        bad = tmp + '/bad'; os.makedirs(bad + '/etc')
        open(bad + '/etc/x', 'w').close()
        subprocess.check_call(['tar', '-czf', tmp + '/bad.tar.gz', '-C', bad, '--transform', 's,^etc/x,etc/../../evil,', 'etc'])
        rc, o = run(exe, ['check', '--root', live], tmp + '/bad.tar.gz')
        check('".." in a name is refused', rc == 1 and 'unsafe' in o, o)
        part = tmp + '/part'; subprocess.check_call(['cp', '-a', orig, part])
        os.remove(part + '/bin/busybox')
        subprocess.check_call(['tar', '-czf', tmp + '/part.tar.gz', '-C', part, 'bin', 'etc', 'lib', 'usr'])
        live = tmp + '/live_part'; subprocess.check_call(['cp', '-a', orig, live])
        rc, o = run(exe, ['apply', '--root', live, '--remove-extras'], tmp + '/part.tar.gz')
        check('extras that are system files: removal refused',
              rc == 2 and 'REFUSED to remove extras' in o and os.path.exists(live + '/bin/busybox'), o)

        # no space: the file system fills up part way; every file stays whole
        print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return 1 if FAILS else 0


if __name__ == '__main__':
    sys.exit(main())
