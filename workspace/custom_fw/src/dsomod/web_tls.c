/* web_tls.c - HTTPS for dsomod web, with BearSSL (MIT, src/bearssl,
 * docs/licenses/BearSSL.txt).
 *
 * The web server (web.c) accepts an HTTPS connection itself (NET_ALLOW, its
 * client table, the address for the login lock-out), makes a socket pair,
 * keeps one end as an ordinary plain-text client and hands the TCP socket and
 * the other end to the TLS process over a SOCK_SEQPACKET pair (SCM_RIGHTS).
 * The TLS process (tls_worker, forked by web.c) runs every TLS connection in
 * one poll() loop with BearSSL's engine and moves the bytes between the two
 * sockets. So nothing in web.c's request code knows about TLS, the children
 * that answer long requests write to their socket as before, and one session
 * cache serves all connections (a browser's further connections resume the
 * session instead of a full handshake).
 *
 * TLS 1.2 only; ECDHE with ChaCha20-Poly1305 first (no AES hardware on the
 * ARM926), then AES-GCM. The key: the user's own certificate and key
 * (/etc/dsomod/https/own.crt, own.key: PEM or DER, RSA or EC), else one the
 * scope made itself on first use: an EC P-256 key and a self-signed
 * certificate for its host name and addresses at that time, valid from
 * 2024 to 9999 so that a wrong clock on either side does not matter.
 */
#include "dsomod.h"
#include "web_tls.h"
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include "bearssl.h"

/* BearSSL's notice, as its licence asks (it is compiled into this binary) */
const char BEARSSL_NOTICE[] __attribute__((used)) =
    "BearSSL: Copyright (c) 2016 Thomas Pornin <pornin@bolet.org>. Permission is hereby "
    "granted, free of charge, to any person obtaining a copy of this software and associated "
    "documentation files (the \"Software\"), to deal in the Software without restriction, "
    "including without limitation the rights to use, copy, modify, merge, publish, distribute, "
    "sublicense, and/or sell copies of the Software, and to permit persons to whom the Software "
    "is furnished to do so, subject to the following conditions: The above copyright notice "
    "and this permission notice shall be included in all copies or substantial portions of "
    "the Software. THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR "
    "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A "
    "PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS "
    "BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, "
    "TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR "
    "OTHER DEALINGS IN THE SOFTWARE.";

#define TLS_MAX_CHAIN 4
#define TLS_FILE_MAX  (64 * 1024)
#define TLS_MAX_CONN  24                /* web.c's 8 clients + its children's */
#define TLS_OBUF      (8192 + 85)       /* records of up to 8 KB out (input: full 16 KB) */
#define TLS_CACHE     64                /* sessions to resume (100 bytes each) */
#define TLS_CLOSE_MS  3000

static br_x509_certificate g_chain[TLS_MAX_CHAIN];
static size_t g_nchain;
static br_skey_decoder_context g_skey;  /* the key (its buffers are inside) */
static int g_ktype;                     /* BR_KEYTYPE_EC / BR_KEYTYPE_RSA */
static char g_fp[3 * 32];
static const char *g_src = "";

const char *tls_fingerprint(void) { return g_fp; }
const char *tls_source(void) { return g_src; }

/* ------------------------------------------------------------------ files */
static int read_all(const char *path, unsigned char **out, size_t *len)
{
    *out = NULL; *len = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    unsigned char *b = malloc(TLS_FILE_MAX + 2);
    size_t n = 0;
    ssize_t r;
    while (b && n < TLS_FILE_MAX && (r = read(fd, b + n, TLS_FILE_MAX - n)) > 0) n += (size_t)r;
    close(fd);
    if (!b || n == 0 || n >= TLS_FILE_MAX) { free(b); errno = EFBIG; return -1; }
    *out = b; *len = n;
    return 0;
}

static int write_file(const char *path, const void *p, size_t n, mode_t mode)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) return -1;
    fchmod(fd, mode);
    const unsigned char *b = p;
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, b + off, n - off);
        if (w <= 0) { if (w < 0 && errno == EINTR) continue; close(fd); unlink(tmp); return -1; }
        off += (size_t)w;
    }
    if (fsync(fd) || close(fd)) { unlink(tmp); return -1; }
    return rename(tmp, path);
}

/* PEM objects (or one DER object) of a file */
typedef struct { unsigned char *b; size_t n, cap; } vbuf_t;
static void vb_add(void *ctx, const void *p, size_t n)
{
    vbuf_t *v = ctx;
    if (v->n + n > v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 2048;
        while (cap < v->n + n) cap *= 2;
        unsigned char *b = realloc(v->b, cap);
        if (!b) return;
        v->b = b; v->cap = cap;
    }
    memcpy(v->b + v->n, p, n);
    v->n += n;
}
typedef tls_obj_t pobj_t;

/* -> number of objects (at most max), -1 on a PEM error */
static int pem_objects(const unsigned char *data, size_t len, pobj_t *o, int max)
{
    int pem = 0;
    for (size_t i = 0; i + 11 <= len && !pem; i++) pem = !memcmp(data + i, "-----BEGIN ", 11);
    if (!pem) {                                             /* DER */
        if (max < 1) return 0;
        o[0].name[0] = 0;
        o[0].der = malloc(len);
        if (!o[0].der) return -1;
        memcpy(o[0].der, data, len); o[0].len = len;
        return 1;
    }
    br_pem_decoder_context pc;
    br_pem_decoder_init(&pc);
    vbuf_t v = {0};
    int n = 0, in = 0, extra = 0;
    while (len > 0 || !extra) {
        if (len == 0) { data = (const unsigned char *)"\n"; len = 1; extra = 1; }   /* no final newline */
        size_t t = br_pem_decoder_push(&pc, data, len);
        data += t; len -= t;
        switch (br_pem_decoder_event(&pc)) {
        case BR_PEM_BEGIN_OBJ:
            if (n < max) snprintf(o[n].name, sizeof o[n].name, "%.63s", br_pem_decoder_name(&pc));
            v.n = 0; in = 1;
            br_pem_decoder_setdest(&pc, vb_add, &v);
            break;
        case BR_PEM_END_OBJ:
            if (in && n < max && v.n) {
                o[n].der = malloc(v.n);
                if (o[n].der) { memcpy(o[n].der, v.b, v.n); o[n].len = v.n; n++; }
            }
            in = 0;
            break;
        case BR_PEM_ERROR:
            free(v.b);
            return -1;
        }
    }
    free(v.b);
    return n;
}

int tls_file_objects(const char *path, tls_obj_t *o, int max)
{
    unsigned char *b;
    size_t n;
    if (read_all(path, &b, &n)) return -1;
    int k = pem_objects(b, n, o, max);
    free(b);
    return k;
}

/* --------------------------------------------------------------- the key */
static void hex_fp(const unsigned char *der, size_t len)
{
    br_sha256_context h;
    unsigned char d[32];
    br_sha256_init(&h);
    br_sha256_update(&h, der, len);
    br_sha256_out(&h, d);
    for (int i = 0; i < 32; i++) sprintf(g_fp + 3 * i, "%02X%s", d[i], i < 31 ? ":" : "");
}

/* the certificate's public key: 0 = it belongs to the loaded private key */
static int key_matches(const unsigned char *der, size_t len, char *err, size_t n)
{
    br_x509_decoder_context xd;
    br_x509_decoder_init(&xd, NULL, NULL);
    br_x509_decoder_push(&xd, der, len);
    const br_x509_pkey *pk = br_x509_decoder_get_pkey(&xd);
    if (!pk) { snprintf(err, n, "the certificate cannot be read (error %d)", br_x509_decoder_last_error(&xd)); return -1; }
    if (pk->key_type != g_ktype) { snprintf(err, n, "the certificate and the key are of different types"); return -1; }
    if (g_ktype == BR_KEYTYPE_EC) {
        const br_ec_private_key *sk = br_skey_decoder_get_ec(&g_skey);
        unsigned char q[BR_EC_KBUF_PUB_MAX_SIZE];
        size_t ql = br_ec_compute_pub(br_ec_get_default(), NULL, q, sk);
        if (!ql || sk->curve != pk->key.ec.curve || ql != pk->key.ec.qlen || memcmp(q, pk->key.ec.q, ql)) {
            snprintf(err, n, "the key does not belong to the certificate");
            return -1;
        }
    } else {
        const br_rsa_private_key *sk = br_skey_decoder_get_rsa(&g_skey);
        br_rsa_compute_modulus mod = br_rsa_compute_modulus_get_default();
        size_t ml = mod(NULL, sk);
        unsigned char *m = ml ? malloc(ml) : NULL;
        int same = m && mod(m, sk) == ml;
        const unsigned char *a = m, *b = pk->key.rsa.n;     /* compare without leading zeros */
        size_t al = ml, bl = pk->key.rsa.nlen;
        while (same && al && !*a) { a++; al--; }
        while (bl && !*b) { b++; bl--; }
        same = same && al == bl && !memcmp(a, b, al);
        free(m);
        if (!same) { snprintf(err, n, "the key does not belong to the certificate"); return -1; }
    }
    return 0;
}

/* certificate file + key file -> g_chain, g_skey; 0 = ok */
static int load_pair(const char *cpath, const char *kpath, char *err, size_t n)
{
    unsigned char *d; size_t len;
    pobj_t o[TLS_MAX_CHAIN + 2];
    memset(o, 0, sizeof o);
    if (read_all(kpath, &d, &len)) { snprintf(err, n, "%s: %s", kpath, strerror(errno)); return -1; }
    int k = pem_objects(d, len, o, 1);
    memset(d, 0, len); free(d);
    if (k < 1) { snprintf(err, n, "%s: no key in it", kpath); return -1; }
    br_skey_decoder_init(&g_skey);
    br_skey_decoder_push(&g_skey, o[0].der, o[0].len);
    memset(o[0].der, 0, o[0].len); free(o[0].der);
    g_ktype = br_skey_decoder_key_type(&g_skey);
    if (br_skey_decoder_last_error(&g_skey) || !g_ktype) {
        snprintf(err, n, "%s: not an RSA or EC private key (error %d)", kpath, br_skey_decoder_last_error(&g_skey));
        return -1;
    }
    memset(o, 0, sizeof o);
    if (read_all(cpath, &d, &len)) { snprintf(err, n, "%s: %s", cpath, strerror(errno)); return -1; }
    int c = pem_objects(d, len, o, TLS_MAX_CHAIN + 2);
    free(d);
    g_nchain = 0;
    for (int i = 0; i < c; i++) {
        if ((!o[i].name[0] || !strcmp(o[i].name, "CERTIFICATE") || !strcmp(o[i].name, "X509 CERTIFICATE"))
            && g_nchain < TLS_MAX_CHAIN) {
            g_chain[g_nchain].data = o[i].der; g_chain[g_nchain].data_len = o[i].len; g_nchain++;
        } else free(o[i].der);
    }
    if (!g_nchain) { snprintf(err, n, "%s: no certificate in it", cpath); return -1; }
    if (key_matches(g_chain[0].data, g_chain[0].data_len, err, n)) return -1;
    hex_fp(g_chain[0].data, g_chain[0].data_len);
    return 0;
}

/* ------------------------------------------------- the self-made certificate */
typedef struct { unsigned char b[1200]; size_t n; int bad; } der_t;
static void d_put(der_t *d, const void *p, size_t n)
{
    if (d->n + n > sizeof d->b) { d->bad = 1; return; }
    memcpy(d->b + d->n, p, n);
    d->n += n;
}
static void d_tlv(der_t *d, int tag, const void *p, size_t n)
{
    unsigned char h[4];
    size_t k = 0;
    h[k++] = (unsigned char)tag;
    if (n < 128) h[k++] = (unsigned char)n;
    else if (n < 256) { h[k++] = 0x81; h[k++] = (unsigned char)n; }
    else { h[k++] = 0x82; h[k++] = (unsigned char)(n >> 8); h[k++] = (unsigned char)n; }
    d_put(d, h, k);
    d_put(d, p, n);
}
static void d_wrap(der_t *out, int tag, const der_t *in) { d_tlv(out, tag, in->b, in->n); if (in->bad) out->bad = 1; }
static void d_oid(der_t *d, const char *oid, size_t n) { d_tlv(d, 0x06, oid, n); }

#define OID(s) s, sizeof s - 1
static const char OID_ECDSA_SHA256[] = "\x2a\x86\x48\xce\x3d\x04\x03\x02";
static const char OID_EC_PUBKEY[] = "\x2a\x86\x48\xce\x3d\x02\x01";
static const char OID_P256[] = "\x2a\x86\x48\xce\x3d\x03\x01\x07";
static const char OID_CN[] = "\x55\x04\x03";
static const char OID_O[] = "\x55\x04\x0a";
static const char OID_BASIC[] = "\x55\x1d\x13";
static const char OID_KU[] = "\x55\x1d\x0f";
static const char OID_EKU[] = "\x55\x1d\x25";
static const char OID_SAN[] = "\x55\x1d\x11";
static const char OID_SERVER_AUTH[] = "\x2b\x06\x01\x05\x05\x07\x03\x01";

/* Name: O=dsomod, CN=host */
static void d_name(der_t *out, const char *host)
{
    der_t a = {0}, s = {0}, o = {0}, nm = {0};
    d_oid(&a, OID(OID_O)); d_tlv(&a, 0x0c, "dsomod", 6);
    d_wrap(&s, 0x30, &a); d_wrap(&nm, 0x31, &s);
    memset(&a, 0, sizeof a); memset(&s, 0, sizeof s);
    d_oid(&a, OID(OID_CN)); d_tlv(&a, 0x0c, host, strlen(host));
    d_wrap(&s, 0x30, &a); d_wrap(&nm, 0x31, &s);
    d_wrap(&o, 0x30, &nm);
    d_put(out, o.b, o.n);
}

/* one extension: SEQUENCE { OID, [critical TRUE], OCTET STRING { value } } */
static void d_ext(der_t *exts, const char *oid, size_t on, int critical, const der_t *val)
{
    der_t e = {0};
    d_oid(&e, oid, on);
    if (critical) d_put(&e, "\x01\x01\xff", 3);
    d_wrap(&e, 0x04, val);
    d_wrap(exts, 0x30, &e);
}

static void host_name(char *h, size_t n)
{
    char raw[64] = "";
    if (gethostname(raw, sizeof raw - 1)) raw[0] = 0;
    size_t k = 0;
    for (const char *p = raw; *p && k + 1 < n; p++)
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-')
            h[k++] = *p;
    h[k] = 0;
    if (!k) snprintf(h, n, "dsomod");
}

static int make_self(char *err, size_t n)
{
    br_hmac_drbg_context rng;
    br_hmac_drbg_init(&rng, &br_sha256_vtable, NULL, 0);
    br_prng_seeder seeder = br_prng_seeder_system(NULL);
    if (!seeder || !seeder(&rng.vtable)) { snprintf(err, n, "no random source"); return -1; }
    const br_ec_impl *ec = br_ec_get_default();
    br_ec_private_key sk;
    br_ec_public_key pk;
    unsigned char kbuf[BR_EC_KBUF_PRIV_MAX_SIZE], pbuf[BR_EC_KBUF_PUB_MAX_SIZE];
    if (!br_ec_keygen(&rng.vtable, ec, &sk, kbuf, BR_EC_secp256r1) || !br_ec_compute_pub(ec, &pk, pbuf, &sk)) {
        snprintf(err, n, "making the key failed");
        return -1;
    }
    char host[48];
    host_name(host, sizeof host);

    der_t tbs = {0}, t = {0}, u = {0};
    d_put(&tbs, "\xa0\x03\x02\x01\x02", 5);                  /* version 3 */
    unsigned char serial[16];
    br_hmac_drbg_generate(&rng, serial, sizeof serial);
    serial[0] = (serial[0] & 0x7f) | 0x40;                   /* positive, 16 bytes */
    d_tlv(&tbs, 0x02, serial, sizeof serial);
    d_oid(&t, OID(OID_ECDSA_SHA256)); d_wrap(&tbs, 0x30, &t);
    d_name(&tbs, host);                                      /* issuer */
    memset(&t, 0, sizeof t);
    d_tlv(&t, 0x17, "240101000000Z", 13);                    /* 2024-01-01 */
    d_tlv(&t, 0x18, "99991231235959Z", 15);                  /* "no expiry" (RFC 5280) */
    d_wrap(&tbs, 0x30, &t);
    d_name(&tbs, host);                                      /* subject */
    memset(&t, 0, sizeof t);
    d_oid(&u, OID(OID_EC_PUBKEY)); d_oid(&u, OID(OID_P256));
    d_wrap(&t, 0x30, &u);
    unsigned char bits[1 + BR_EC_KBUF_PUB_MAX_SIZE];
    bits[0] = 0; memcpy(bits + 1, pk.q, pk.qlen);
    d_tlv(&t, 0x03, bits, pk.qlen + 1);
    d_wrap(&tbs, 0x30, &t);                                  /* subjectPublicKeyInfo */

    der_t exts = {0}, v = {0};
    d_put(&v, "\x30\x00", 2); d_ext(&exts, OID(OID_BASIC), 1, &v);           /* not a CA */
    memset(&v, 0, sizeof v);
    d_put(&v, "\x03\x02\x07\x80", 4); d_ext(&exts, OID(OID_KU), 1, &v);      /* digitalSignature */
    memset(&v, 0, sizeof v); memset(&u, 0, sizeof u);
    d_oid(&u, OID(OID_SERVER_AUTH)); d_wrap(&v, 0x30, &u); d_ext(&exts, OID(OID_EKU), 0, &v);
    memset(&v, 0, sizeof v); memset(&u, 0, sizeof u);
    char local[64];
    snprintf(local, sizeof local, "%s.local", host);
    d_tlv(&u, 0x82, local, strlen(local));                    /* dNSName: mDNS */
    d_tlv(&u, 0x82, host, strlen(host));
    struct ifaddrs *ifa = NULL, *i;
    int nip = 0;
    if (!getifaddrs(&ifa)) {
        for (i = ifa; i && nip < 8; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
            uint32_t a = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
            if ((ntohl(a) >> 24) == 127) continue;
            d_tlv(&u, 0x87, &a, 4);                           /* iPAddress */
            nip++;
        }
        freeifaddrs(ifa);
    }
    d_wrap(&v, 0x30, &u); d_ext(&exts, OID(OID_SAN), 0, &v);
    memset(&t, 0, sizeof t);
    d_wrap(&t, 0x30, &exts);
    d_wrap(&tbs, 0xa3, &t);

    der_t tbs_s = {0};
    d_wrap(&tbs_s, 0x30, &tbs);
    unsigned char hash[32], sig[80];
    br_sha256_context h;
    br_sha256_init(&h); br_sha256_update(&h, tbs_s.b, tbs_s.n); br_sha256_out(&h, hash);
    size_t sl = br_ecdsa_i31_sign_asn1(ec, &br_sha256_vtable, hash, &sk, sig);
    der_t cert = {0}, all = {0};
    d_put(&cert, tbs_s.b, tbs_s.n);
    memset(&t, 0, sizeof t);
    d_oid(&t, OID(OID_ECDSA_SHA256)); d_wrap(&cert, 0x30, &t);
    unsigned char sbits[1 + sizeof sig];
    sbits[0] = 0; memcpy(sbits + 1, sig, sl);
    d_tlv(&cert, 0x03, sbits, sl + 1);
    d_wrap(&all, 0x30, &cert);
    if (!sl || all.bad || tbs_s.bad) { snprintf(err, n, "making the certificate failed"); return -1; }

    unsigned char kder[256];
    size_t kl = br_encode_ec_raw_der(NULL, &sk, &pk);
    if (!kl || kl > sizeof kder || br_encode_ec_raw_der(kder, &sk, &pk) != kl) { snprintf(err, n, "encoding the key failed"); return -1; }
    mkdir(CONF_DIR, 0755);
    mkdir(TLS_DIR, 0700);
    int bad = write_file(TLS_KEY, kder, kl, 0600) || write_file(TLS_CERT, all.b, all.n, 0644);
    memset(kder, 0, sizeof kder); memset(kbuf, 0, sizeof kbuf);
    if (bad) { snprintf(err, n, "%s: %s", TLS_DIR, strerror(errno)); return -1; }
    sync();
    fprintf(stderr, "web: https: made a key and a self-signed certificate for %s (%d addresses)\n", host, nip);
    return 0;
}

int tls_setup(char *err, size_t n)
{
    struct stat st;
    if (!stat(TLS_OWN_CERT, &st) || !stat(TLS_OWN_KEY, &st)) {
        if (!load_pair(TLS_OWN_CERT, TLS_OWN_KEY, err, n)) { g_src = "own"; return 0; }
        return -1;                     /* the user's files are wrong: say so, do not fall back */
    }
    if (stat(TLS_KEY, &st) || stat(TLS_CERT, &st)) {
        if (make_self(err, n)) return -1;
    }
    if (load_pair(TLS_CERT, TLS_KEY, err, n)) return -1;
    g_src = "self-made";
    return 0;
}

int tls_cert_cmd(int renew)
{
    char err[200];
    struct stat st;
    if (renew) {
        if (!stat(TLS_OWN_CERT, &st) || !stat(TLS_OWN_KEY, &st))
            printf("note: %s / %s are used instead while they are there\n", TLS_OWN_CERT, TLS_OWN_KEY);
        unlink(TLS_KEY); unlink(TLS_CERT);
        if (make_self(err, sizeof err)) { fprintf(stderr, "https: %s\n", err); return 1; }
    }
    if (tls_setup(err, sizeof err)) { fprintf(stderr, "https: %s\n", err); return 1; }
    printf("certificate: %s (%s)\n", g_src, !strcmp(g_src, "own") ? TLS_OWN_CERT : TLS_CERT);
    printf("key:         %s\n", g_ktype == BR_KEYTYPE_EC ? "EC" : "RSA");
    printf("chain:       %d certificate(s)\n", (int)g_nchain);
    printf("SHA-256:     %s\n", g_fp);
    if (renew) printf("The web server uses it from its next start (dsomod-net restart, or a reboot).\n");
    return 0;
}

/* ------------------------------------------------------------ hand-over */
int tls_hand(int ctl, int tcp, int plain)
{
    char byte = 'c';
    struct iovec iov = { &byte, 1 };
    union { struct cmsghdr h; char b[CMSG_SPACE(2 * sizeof(int))]; } u;
    memset(&u, 0, sizeof u);
    struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.b, .msg_controllen = sizeof u.b };
    struct cmsghdr *h = CMSG_FIRSTHDR(&m);
    h->cmsg_level = SOL_SOCKET; h->cmsg_type = SCM_RIGHTS; h->cmsg_len = CMSG_LEN(2 * sizeof(int));
    int fds[2] = { tcp, plain };
    memcpy(CMSG_DATA(h), fds, sizeof fds);
    return sendmsg(ctl, &m, MSG_NOSIGNAL | MSG_DONTWAIT) == 1 ? 0 : -1;
}

/* ------------------------------------------------------------ the worker */
typedef struct {
    int t, p;                           /* TCP (encrypted), plain (web.c's socket pair) */
    int peof;                           /* web.c closed its side: close_notify, then end */
    long long since, last;
    br_ssl_server_context sc;
    unsigned char ibuf[BR_SSL_BUFSIZE_INPUT], obuf[TLS_OBUF];
} tconn_t;

static tconn_t *g_tc[TLS_MAX_CONN];
static br_ssl_session_cache_lru g_lru;
static unsigned char g_lru_store[100 * TLS_CACHE];

static long long ms_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void server_init(br_ssl_server_context *cc)
{
    static const uint16_t suites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
        BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
    };
    br_ssl_server_zero(cc);
    br_ssl_engine_set_versions(&cc->eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(&cc->eng, suites, sizeof suites / sizeof suites[0]);
    br_ssl_engine_set_default_ec(&cc->eng);
    br_ssl_engine_set_hash(&cc->eng, br_sha1_ID, &br_sha1_vtable);
    br_ssl_engine_set_hash(&cc->eng, br_sha224_ID, &br_sha224_vtable);
    br_ssl_engine_set_hash(&cc->eng, br_sha256_ID, &br_sha256_vtable);
    br_ssl_engine_set_hash(&cc->eng, br_sha384_ID, &br_sha384_vtable);
    br_ssl_engine_set_hash(&cc->eng, br_sha512_ID, &br_sha512_vtable);
    br_ssl_engine_set_prf_sha256(&cc->eng, &br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(&cc->eng, &br_tls12_sha384_prf);
    br_ssl_engine_set_default_chapol(&cc->eng);
    br_ssl_engine_set_default_aes_gcm(&cc->eng);
    br_ssl_engine_add_flags(&cc->eng, BR_OPT_ENFORCE_SERVER_PREFERENCES | BR_OPT_NO_RENEGOTIATION);
    if (g_ktype == BR_KEYTYPE_EC)
        br_ssl_server_set_single_ec(cc, g_chain, g_nchain, br_skey_decoder_get_ec(&g_skey),
                                    BR_KEYTYPE_SIGN, BR_KEYTYPE_EC, br_ec_get_default(), br_ecdsa_i31_sign_asn1);
    else
        br_ssl_server_set_single_rsa(cc, g_chain, g_nchain, br_skey_decoder_get_rsa(&g_skey),
                                     BR_KEYTYPE_SIGN, br_rsa_private_get_default(), br_rsa_pkcs1_sign_get_default());
    br_ssl_server_set_cache(cc, &g_lru.vtable);
}

static void conn_end(int k)
{
    tconn_t *c = g_tc[k];
    if (!c) return;
    static long long last_log;
    int e = br_ssl_engine_last_error(&c->sc.eng);
    long long t = ms_now();
    /* 0: fine; BR_ERR_RECV_FATAL_ALERT + 42..48: the browser does not trust
     * the certificate yet (said once a minute at most) */
    if (e && t - last_log > 60000) {
        fprintf(stderr, "web: https: a connection failed (BearSSL error %d)\n", e);
        last_log = t;
    }
    close(c->t); close(c->p);
    memset(c, 0, sizeof *c);           /* (no key material is kept in it, but still) */
    free(c);
    g_tc[k] = NULL;
}

static void conn_new(int t, int p)
{
    int k = -1;
    for (int i = 0; i < TLS_MAX_CONN; i++) if (!g_tc[i]) { k = i; break; }
    if (k < 0) {                        /* full: end the one idle the longest */
        k = 0;
        for (int i = 1; i < TLS_MAX_CONN; i++) if (g_tc[i]->last < g_tc[k]->last) k = i;
        conn_end(k);
    }
    tconn_t *c = malloc(sizeof *c);
    if (!c) { close(t); close(p); return; }
    memset(&c->sc, 0, sizeof c->sc);
    c->t = t; c->p = p; c->peof = 0; c->since = c->last = ms_now();
    fcntl(t, F_SETFL, O_NONBLOCK); fcntl(t, F_SETFD, FD_CLOEXEC);
    fcntl(p, F_SETFL, O_NONBLOCK); fcntl(p, F_SETFD, FD_CLOEXEC);
    int one = 1;
    setsockopt(t, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    server_init(&c->sc);
    br_ssl_engine_set_buffers_bidi(&c->sc.eng, c->ibuf, sizeof c->ibuf, c->obuf, sizeof c->obuf);
    if (!br_ssl_server_reset(&c->sc)) { close(t); close(p); free(c); return; }
    g_tc[k] = c;
}

/* one step of connection k for the events in rt (TCP) and rp (plain);
 * 0 = keep it, -1 = end it */
static int conn_step(tconn_t *c, short rt, short rp)
{
    br_ssl_engine_context *e = &c->sc.eng;
    unsigned st = br_ssl_engine_current_state(e);
    size_t len;
    unsigned char *b;
    if (st & BR_SSL_CLOSED) return -1;
    if ((rt & POLLOUT) && (st & BR_SSL_SENDREC)) {
        b = br_ssl_engine_sendrec_buf(e, &len);
        ssize_t w = write(c->t, b, len);
        if (w < 0 && errno != EAGAIN && errno != EINTR) return -1;
        if (w > 0) { br_ssl_engine_sendrec_ack(e, (size_t)w); c->last = ms_now(); }
        st = br_ssl_engine_current_state(e);
    }
    if ((rt & POLLIN) && (st & BR_SSL_RECVREC)) {
        b = br_ssl_engine_recvrec_buf(e, &len);
        ssize_t r = read(c->t, b, len);
        if (r == 0) return -1;                              /* the browser closed */
        if (r < 0 && errno != EAGAIN && errno != EINTR) return -1;
        if (r > 0) { br_ssl_engine_recvrec_ack(e, (size_t)r); c->last = ms_now(); }
        st = br_ssl_engine_current_state(e);
    } else if ((rt & (POLLHUP | POLLERR)) && !(rt & POLLIN)) return -1;
    if ((rp & POLLOUT) && (st & BR_SSL_RECVAPP)) {
        b = br_ssl_engine_recvapp_buf(e, &len);
        ssize_t w = write(c->p, b, len);
        if (w < 0 && errno != EAGAIN && errno != EINTR) return -1;
        if (w > 0) br_ssl_engine_recvapp_ack(e, (size_t)w);
        st = br_ssl_engine_current_state(e);
    }
    if ((rp & (POLLIN | POLLHUP)) && (st & BR_SSL_SENDAPP) && !c->peof) {
        b = br_ssl_engine_sendapp_buf(e, &len);
        ssize_t r = read(c->p, b, len);
        if (r > 0) { br_ssl_engine_sendapp_ack(e, (size_t)r); br_ssl_engine_flush(e, 0); }
        else if (r == 0 || (errno != EAGAIN && errno != EINTR)) {
            c->peof = 1; c->since = ms_now();
            br_ssl_engine_flush(e, 0);
            br_ssl_engine_close(e);                          /* close_notify */
        }
        st = br_ssl_engine_current_state(e);
    }
    if (c->peof && (!(st & BR_SSL_SENDREC) || ms_now() - c->since > TLS_CLOSE_MS)) return -1;
    return st & BR_SSL_CLOSED ? -1 : 0;
}

void tls_worker(int ctl)
{
    br_ssl_session_cache_lru_init(&g_lru, g_lru_store, sizeof g_lru_store);
    fcntl(ctl, F_SETFL, O_NONBLOCK);
    for (;;) {
        struct pollfd pf[1 + 2 * TLS_MAX_CONN];
        int map[1 + 2 * TLS_MAX_CONN], n = 0;
        pf[n].fd = ctl; pf[n].events = POLLIN; map[n++] = -1;
        for (int k = 0; k < TLS_MAX_CONN; k++) {
            tconn_t *c = g_tc[k];
            if (!c) continue;
            unsigned st = br_ssl_engine_current_state(&c->sc.eng);
            if (st & BR_SSL_CLOSED) { conn_end(k); continue; }
            pf[n].fd = c->t;
            pf[n].events = (st & BR_SSL_SENDREC ? POLLOUT : 0) | (st & BR_SSL_RECVREC ? POLLIN : 0);
            map[n++] = k;
            pf[n].fd = c->p;
            pf[n].events = (st & BR_SSL_RECVAPP ? POLLOUT : 0) | (st & BR_SSL_SENDAPP && !c->peof ? POLLIN : 0);
            map[n++] = k;
        }
        int r = poll(pf, n, 1000);
        if (r < 0 && errno != EINTR) _exit(1);
        if (r > 0 && pf[0].revents) {
            char byte;
            struct iovec iov = { &byte, 1 };
            union { struct cmsghdr h; char b[CMSG_SPACE(2 * sizeof(int))]; } u;
            struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = u.b, .msg_controllen = sizeof u.b };
            ssize_t got;
            while ((got = recvmsg(ctl, &m, MSG_CMSG_CLOEXEC)) > 0) {
                struct cmsghdr *h = CMSG_FIRSTHDR(&m);
                if (h && h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS &&
                    h->cmsg_len == CMSG_LEN(2 * sizeof(int))) {
                    int fds[2];
                    memcpy(fds, CMSG_DATA(h), sizeof fds);
                    conn_new(fds[0], fds[1]);
                }
                m.msg_controllen = sizeof u.b;
            }
            if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) _exit(0);   /* web.c is gone */
        }
        for (int i = 1; r > 0 && i < n; i += 2) {
            int k = map[i];
            if (!g_tc[k]) continue;
            if (conn_step(g_tc[k], pf[i].revents, pf[i + 1].revents)) conn_end(k);
        }
        long long t = ms_now();
        for (int k = 0; k < TLS_MAX_CONN; k++)
            if (g_tc[k] && g_tc[k]->peof && t - g_tc[k]->since > TLS_CLOSE_MS) conn_end(k);
    }
}
