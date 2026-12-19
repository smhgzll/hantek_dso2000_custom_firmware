#!/usr/bin/env python3
"""menuxml_test.py MENUXML_TEST [DIR...]: phoenix's menu files in DIR (from a
firmware unpacked on this PC; they are not in this repository), their items
counted by Python's XML parser and by menuxml.h.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import glob, os, subprocess, sys
import xml.etree.ElementTree as ET

args, bad = [], set()
for d in sys.argv[2:]:
    for f in sorted(glob.glob(glob.escape(d) + '/*_menu.xml')):
        try:
            args += [f, str(len(ET.parse(f).getroot()))]
        except ET.ParseError:
            bad.add(os.path.basename(f))
r = subprocess.run([sys.argv[1]] + args)
print('   %d of phoenix\'s menu files%s' % (len(args) // 2, '' if args else ' (none on this PC)'))
if bad:
    print('   left out, not well-formed: ' + ' '.join(sorted(bad)))
sys.exit(r.returncode)
