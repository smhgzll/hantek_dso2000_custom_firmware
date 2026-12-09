#!/usr/bin/env python3
"""official_files.py - the main package installs Hantek's firmware files with
dsomod-switch (staged, then renamed: docs/RECOVERY.md B1) in place of
Hantek's do_update.sh, which copies them over the old ones with cp.

  python3 -I scripts/official_files.py PACKAGE_DIR > files.list

PACKAGE_DIR is the official package as mkpkg.sh copies it (do_update.sh with
WORKPATH already re-pointed). Every step do_update.sh would run must be one
of the steps below, or this refuses (exit 1), so a different Hantek script is
never half-understood. Output: SRC<TAB>DST<TAB>keep lines, SRC relative to
PACKAGE_DIR. keep: an existing file keeps its mode, as with Hantek's cp.
"""
import os, re, sys

pkg = sys.argv[1]
script = open(os.path.join(pkg, 'do_update.sh')).read()

# the steps of a regular Hantek update (20250418 and the releases around it),
# whitespace collapsed; the comments are ignored
KNOWN = {
    'WORKPATH=/dso/var/run/package/official': None,
    'echo "-------------------update start------------------"': None,
    'echo "-------------------update end------------------"': None,
    'sync': None,
    'cp $WORKPATH/package/fpga/* /lib/firmware/psram_board_test.fs.bin -rf': 'fpga',
    'cp $WORKPATH/package/help/help.db /dso/app/': 'help',
    'cp $WORKPATH/package/font /dso/app/ -rf': 'font',
    'cp $WORKPATH/package/root/* -rf /': 'root',
    # /dso/app/home/ref: made by the main package itself
    'if [ ! -d /dso/app/home/ref ]': None, 'then': None, 'mkdir /dso/app/home/ref': None, 'fi': None,
    # Hantek's hook that runs /mnt/udisk/do_other_update from the USB stick:
    # left out on purpose (dsomod's package does not run files from the stick)
    'if [ -f /mnt/udisk/do_other_update ];then': None,
    'chmod +x /mnt/udisk/do_other_update': None,
    '/mnt/udisk/do_other_update': None,
}

steps = []
for line in script.splitlines():
    line = line.split('#', 1)[0].strip() if not line.lstrip().startswith('#!') else ''
    line = re.sub(r'\s+', ' ', line)
    if not line:
        continue
    if line not in KNOWN:
        sys.exit(f'official_files.py: unknown step in do_update.sh: {line!r} - check it by hand')
    if KNOWN[line]:
        steps.append(KNOWN[line])

out = []
def walk(rel_dir, dst_dir):
    base = os.path.join(pkg, rel_dir)
    for root, dirs, files in os.walk(base):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(root, f)
            rel = os.path.relpath(p, pkg)
            if os.path.islink(p) or not os.path.isfile(p):
                sys.exit(f'official_files.py: {rel} is not a plain file')
            if '\t' in rel or '\n' in rel:
                sys.exit(f'official_files.py: odd file name {rel!r}')
            out.append((rel, dst_dir + '/' + os.path.relpath(p, base)))

for s in steps:
    if s == 'fpga':
        fs = sorted(os.listdir(os.path.join(pkg, 'fpga')))
        if len(fs) != 1:
            sys.exit('official_files.py: fpga/ must hold exactly one bitstream')
        out.append(('fpga/' + fs[0], '/lib/firmware/psram_board_test.fs.bin'))
    elif s == 'help':
        out.append(('help/help.db', '/dso/app/help.db'))
    elif s == 'font':
        walk('font', '/dso/app/font')
    elif s == 'root':
        walk('root', '')

if not out:
    sys.exit('official_files.py: no files')
for src, dst in out:
    print(f'{src}\t{dst}\tkeep')
