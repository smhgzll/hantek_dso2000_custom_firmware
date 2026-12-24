#!/usr/bin/env python3
"""Make src/dsomod/wx_ca.h: the root certificates the weather's connection
accepts (docs/SCREENSAVER.md), as BearSSL trust anchors.

    python3 scripts/mkca.py CA-BUNDLE.pem OUT.h

Taken out of a system's CA bundle by name; the SHA-256 of each certificate is
checked against the one Let's Encrypt publishes."""
import re
import sys

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, rsa

WANT = {
    'ISRG Root X1': '96bcec06264976f37460779acf28c5a7cfe8a3c0aae11a8ffcee05c0bddf08c6',
    'ISRG Root X2': '69729b8e15a86efc177a57afb7171dfc64add28c2fca8cf1507e34453ccb1470',
}


def rows(b):
    return ''.join('    ' + ' '.join('0x%02x,' % c for c in b[i:i + 16]) + '\n' for i in range(0, len(b), 16))


def main():
    pem = open(sys.argv[1], 'rb').read()
    found = {}
    for m in re.finditer(rb'-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----', pem, re.S):
        c = x509.load_pem_x509_certificate(m.group(0))
        cn = c.subject.get_attributes_for_oid(x509.NameOID.COMMON_NAME)
        if cn and cn[0].value in WANT:
            assert c.fingerprint(hashes.SHA256()).hex() == WANT[cn[0].value], cn[0].value + ': not the known certificate'
            found[cn[0].value] = c
    assert set(found) == set(WANT), 'missing: %s' % (set(WANT) - set(found))
    out = ['/* wx_ca.h - made by scripts/mkca.py: the two root certificates of Let\'s\n'
           ' * Encrypt, which the weather service\'s certificate must come from\n'
           ' * (docs/SCREENSAVER.md). Do not edit. */\n#pragma once\n#include <bearssl.h>\n\n']
    ta = []
    for i, (name, c) in enumerate(sorted(found.items())):
        dn = c.subject.public_bytes()
        k = c.public_key()
        out.append('/* %s, SHA-256 %s, until %s */\n' % (name, WANT[name], c.not_valid_after_utc.date()))
        out.append('static const unsigned char WX_DN%d[] = {\n%s};\n' % (i, rows(dn)))
        if isinstance(k, rsa.RSAPublicKey):
            n = k.public_numbers()
            out.append('static const unsigned char WX_N%d[] = {\n%s};\n' % (i, rows(n.n.to_bytes((n.n.bit_length() + 7) // 8, 'big'))))
            out.append('static const unsigned char WX_E%d[] = { %s };\n\n' % (i, ', '.join('0x%02x' % b for b in n.e.to_bytes(3, 'big'))))
            key = '.key_type = BR_KEYTYPE_RSA, .key = { .rsa = { (unsigned char *)WX_N%d, sizeof WX_N%d, (unsigned char *)WX_E%d, sizeof WX_E%d } }' % ((i,) * 4)
        else:
            assert isinstance(k, ec.EllipticCurvePublicKey) and k.curve.name == 'secp384r1'
            q = k.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
            out.append('static const unsigned char WX_Q%d[] = {\n%s};\n\n' % (i, rows(q)))
            key = '.key_type = BR_KEYTYPE_EC, .key = { .ec = { BR_EC_secp384r1, (unsigned char *)WX_Q%d, sizeof WX_Q%d } }' % (i, i)
        ta.append('    { .dn = { (unsigned char *)WX_DN%d, sizeof WX_DN%d }, .flags = BR_X509_TA_CA, .pkey = { %s } },\n' % (i, i, key))
    out.append('static const br_x509_trust_anchor WX_TA[] = {\n%s};\n#define WX_TA_N (sizeof WX_TA / sizeof WX_TA[0])\n' % ''.join(ta))
    open(sys.argv[2], 'w').write(''.join(out))


main()
