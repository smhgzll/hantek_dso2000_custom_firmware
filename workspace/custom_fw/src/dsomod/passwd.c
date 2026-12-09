/* passwd.c - one login for the web page and SSH: user "admin".
 *
 *   dsomod ssh-user     give /etc/passwd + /etc/shadow an "admin" account
 *                       with the web page's password (run by dsomod-net)
 *   dsomod password [NEW|-]   is the default still in use? / set a new one
 *                       (- reads it from stdin)
 *
 * The stock root account has an empty password (the serial console logs in
 * without one). dropbear never accepts an empty password, so over SSH root
 * stays key-only and the serial console keeps working as before. "admin" is
 * a second name for uid 0 ("dsomod admin" in the GECOS field marks it as
 * ours), its password is the one in /etc/dsomod/web_password, hashed as
 * SHA-256 crypt ("$5$", known to the scope's glibc 2.23; the toolchain has
 * no static libcrypt, so the hash is made here). While that is still the
 * default "admin", admin's hash is "*": no password logs in over SSH (keys
 * in /root/.ssh/authorized_keys still do) until the web page, WEB_PASSWORD=
 * in dsomod_wifi.txt or "dsomod password" sets a new one.
 */
#include "dsomod.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

/* ------------------------------------------------------------------ SHA-256 */
typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } sha256_t;

static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))

static void sha256_block(sha256_t *s, const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
    e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha256_init(sha256_t *s)
{
    static const uint32_t iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, iv, sizeof iv);
    s->len = 0; s->n = 0;
}

static void sha256_add(sha256_t *s, const void *data, size_t n)
{
    const uint8_t *p = data;
    s->len += n;
    while (n) {
        size_t k = 64 - s->n < n ? 64 - s->n : n;
        memcpy(s->buf + s->n, p, k);
        s->n += k; p += k; n -= k;
        if (s->n == 64) { sha256_block(s, s->buf); s->n = 0; }
    }
}

static void sha256_done(sha256_t *s, uint8_t out[32])
{
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80, zero = 0, lenb[8];
    sha256_add(s, &pad, 1);
    while (s->n != 56) sha256_add(s, &zero, 1);
    for (int i = 0; i < 8; i++) lenb[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_add(s, lenb, 8);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(s->h[i] >> 24); out[4 * i + 1] = (uint8_t)(s->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(s->h[i] >> 8); out[4 * i + 3] = (uint8_t)s->h[i];
    }
}

/* ------------------------------------------------- SHA-256 crypt ("$5$") */
/* Ulrich Drepper's "Unix crypt using SHA-256", default 5000 rounds, as in
 * glibc's sha256-crypt.c. out: "$5$<salt>$<43 chars>". */
static const char B64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static void sha256_crypt(const char *key, const char *salt, char *out, size_t outlen)
{
    size_t kl = strlen(key), sl = strcspn(salt, "$");
    if (sl > 16) sl = 16;
    uint8_t a[32], t[32], p[64], s16[16];
    sha256_t c, x;
    if (kl > sizeof p) kl = sizeof p;

    sha256_init(&x); sha256_add(&x, key, kl); sha256_add(&x, salt, sl); sha256_add(&x, key, kl);
    sha256_done(&x, a);
    sha256_init(&c); sha256_add(&c, key, kl); sha256_add(&c, salt, sl);
    size_t n;
    for (n = kl; n > 32; n -= 32) sha256_add(&c, a, 32);
    sha256_add(&c, a, n);
    for (n = kl; n > 0; n >>= 1)
        if (n & 1) sha256_add(&c, a, 32); else sha256_add(&c, key, kl);
    sha256_done(&c, a);

    sha256_init(&x);
    for (n = 0; n < kl; n++) sha256_add(&x, key, kl);
    sha256_done(&x, t);
    for (n = 0; n < kl; n++) p[n] = t[n % 32];
    sha256_init(&x);
    for (n = 0; n < 16u + a[0]; n++) sha256_add(&x, salt, sl);
    sha256_done(&x, t);
    memcpy(s16, t, sl);

    for (int r = 0; r < 5000; r++) {
        sha256_init(&c);
        if (r & 1) sha256_add(&c, p, kl); else sha256_add(&c, a, 32);
        if (r % 3) sha256_add(&c, s16, sl);
        if (r % 7) sha256_add(&c, p, kl);
        if (r & 1) sha256_add(&c, a, 32); else sha256_add(&c, p, kl);
        sha256_done(&c, a);
    }

    static const uint8_t ord[11][3] = { {0,10,20}, {21,1,11}, {12,22,2}, {3,13,23}, {24,4,14},
        {15,25,5}, {6,16,26}, {27,7,17}, {18,28,8}, {9,19,29}, {0,31,30} };
    char enc[44], *e = enc;
    for (int i = 0; i < 11; i++) {
        uint32_t w = (i == 10 ? 0 : (uint32_t)a[ord[i][0]] << 16) | (uint32_t)a[ord[i][1]] << 8 | a[ord[i][2]];
        for (int k = 0; k < (i == 10 ? 3 : 4); k++) { *e++ = B64[w & 63]; w >>= 6; }
    }
    *e = 0;
    snprintf(out, outlen, "$5$%.*s$%s", (int)sl, salt, enc);
    memset(p, 0, sizeof p);
}

/* ------------------------------------------- hashes for other passwords */
/* the SCPI password (scpi.c) is kept as a "$5$" hash like admin's in
 * /etc/shadow: pw_hash makes one with a random salt, pw_hash_ok checks a
 * password against one in constant time */
static int urandom(void *buf, size_t n)
{
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t k = read(fd, buf, n);
    close(fd);
    return k == (ssize_t)n ? 0 : -1;
}

/* a file's SHA-256 as 64 hex digits (report.c: phoenix's identity) */
int sha256_file(const char *path, char hex[65])
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    sha256_t x;
    sha256_init(&x);
    static uint8_t buf[16384];
    ssize_t k;
    while ((k = read(fd, buf, sizeof buf)) > 0) sha256_add(&x, buf, (size_t)k);
    close(fd);
    if (k < 0) return -1;
    uint8_t h[32];
    sha256_done(&x, h);
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", h[i]);
    return 0;
}

int pw_hash(const char *pw, char *out, size_t n)
{
    unsigned char r[16];
    char salt[17];
    if (urandom(r, sizeof r)) return -1;
    for (int i = 0; i < 16; i++) salt[i] = B64[r[i] & 63];
    salt[16] = 0;
    sha256_crypt(pw, salt, out, n);
    return 0;
}

int pw_equal(const char *a, const char *b)       /* constant time for equal lengths */
{
    size_t la = strlen(a), lb = strlen(b);
    unsigned d = la != lb;
    for (size_t i = 0; i < la && i < lb; i++) d |= (unsigned char)(a[i] ^ b[i]);
    return !d;
}

int pw_hash_ok(const char *pw, const char *hash)
{
    if (strncmp(hash, "$5$", 3) || !strchr(hash + 3, '$')) return 0;
    char h[128];
    sha256_crypt(pw, hash + 3, h, sizeof h);
    int ok = pw_equal(h, hash);
    memset(h, 0, sizeof h);
    return ok;
}

/* n characters a person can read off the screen and type: no 0/O, 1/l/I */
int pw_random(char *out, int n)
{
    static const char A[] = "23456789abcdefghjkmnpqrstuvwxyz";   /* 31 */
    unsigned char r[64];
    if (n < 1 || n > 63) return -1;
    for (int i = 0; i < n; ) {
        if (urandom(r, sizeof r)) return -1;
        for (size_t k = 0; k < sizeof r && i < n; k++)
            if (r[k] < 248) out[i++] = A[r[k] % 31];   /* 248 = 8 * 31: no bias */
    }
    out[n] = 0;
    memset(r, 0, sizeof r);
    return 0;
}

/* ------------------------------------------------------------ the account */
#define ADMIN_PW_LINE "admin:x:0:0:dsomod admin:/root:/bin/sh"

static char *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char *b = malloc(65536);
    size_t n = b ? fread(b, 1, 65535, f) : 0;
    fclose(f);
    if (!b) return NULL;
    b[n] = 0; *len = n;
    return b;
}

/* the "admin:" line of a passwd/shadow text, NUL-terminated copy in line */
static int find_admin(const char *text, char *line, size_t n)
{
    for (const char *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
        if (!strncmp(l, "admin:", 6)) {
            size_t k = strcspn(l, "\n");
            snprintf(line, n, "%.*s", (int)k, l);
            return 1;
        }
    return 0;
}

/* text without its "admin:" line + new_line, written like the file was */
static int rewrite(const char *path, const char *text, const char *new_line, mode_t mode)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.dsomod", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) { fprintf(stderr, "ssh-user: %s: %s\n", tmp, strerror(errno)); return -1; }
    FILE *f = fdopen(fd, "w");
    for (const char *l = text; *l; ) {
        size_t k = strcspn(l, "\n");
        if (strncmp(l, "admin:", 6)) fprintf(f, "%.*s\n", (int)k, l);
        l += k + (l[k] == '\n');
    }
    fprintf(f, "%s\n", new_line);
    fflush(f); fsync(fd);
    if (fclose(f) || rename(tmp, path)) { fprintf(stderr, "ssh-user: %s: %s\n", path, strerror(errno)); unlink(tmp); return -1; }
    return 0;
}

int cmd_ssh_user(int argc, char **argv)
{
    char pw[64], line[256];
    if (argc == 4 && !strcmp(argv[1], "--hash")) {   /* test: compare with openssl passwd -5 */
        sha256_crypt(argv[2], argv[3], line, sizeof line);
        puts(line);
        return 0;
    }
    web_password_get(pw, sizeof pw);
    int locked = !strcmp(pw, WEB_DEFAULT_PASSWORD);
    size_t plen, slen;
    char *pwd = slurp("/etc/passwd", &plen), *sh = slurp("/etc/shadow", &slen);
    if (!pwd || !sh) { fprintf(stderr, "ssh-user: cannot read /etc/passwd or /etc/shadow\n"); free(pwd); free(sh); return 1; }
    int rc = 0, have_pw = find_admin(pwd, line, sizeof line);
    if (have_pw && !strstr(line, ":dsomod admin:")) {
        fprintf(stderr, "ssh-user: /etc/passwd has an \"admin\" that is not ours, left alone\n");
        free(pwd); free(sh); return 1;
    }
    if (!have_pw && rewrite("/etc/passwd", pwd, ADMIN_PW_LINE, 0644)) rc = 1;

    /* password still right: nothing to write (the salt is in the hash) */
    char hash[128] = "";
    if (find_admin(sh, line, sizeof line)) {
        char *h = line + 6, *end = strchr(h, ':');
        if (end) {
            *end = 0;
            if (locked && !strcmp(h, "*")) {
                printf("ssh-user: admin has no SSH password while the default one is in use\n");
                free(pwd); free(sh); return rc;
            }
            if (!locked && !strncmp(h, "$5$", 3)) {
                sha256_crypt(pw, h + 3, hash, sizeof hash);
                if (!strcmp(hash, h)) { printf("ssh-user: admin is up to date\n"); free(pwd); free(sh); return rc; }
            }
        }
    }
    if (locked) {
        if (rewrite("/etc/shadow", sh, "admin:*::0:99999:7:::", 0600)) rc = 1;
        else printf("ssh-user: admin has no SSH password until the default one is changed\n");
        free(pwd); free(sh);
        return rc;
    }
    unsigned char r[16];
    char salt[17];
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0 || read(fd, r, sizeof r) != (ssize_t)sizeof r) {
        fprintf(stderr, "ssh-user: no /dev/urandom\n");
        if (fd >= 0) close(fd);
        free(pwd); free(sh); return 1;
    }
    close(fd);
    for (int i = 0; i < 16; i++) salt[i] = B64[r[i] & 63];
    salt[16] = 0;
    sha256_crypt(pw, salt, hash, sizeof hash);
    snprintf(line, sizeof line, "admin:%s::0:99999:7:::", hash);
    if (rewrite("/etc/shadow", sh, line, 0600)) rc = 1;
    else printf("ssh-user: admin password set (same as the web page)\n");
    free(pwd); free(sh);
    return rc;
}

/* "dsomod password": state, or a new password for the web page + SSH admin */
int cmd_password(int argc, char **argv)
{
    if (argc < 2) {
        printf("login: user %s, %s\n", WEB_USER, web_password_is_default()
               ? "still the default password: set a new one (web page, WEB_PASSWORD= or dsomod password NEW)"
               : "own password set");
        return 0;
    }
    char pw[128];
    if (!strcmp(argv[1], "-")) {
        if (!fgets(pw, sizeof pw, stdin)) return 1;
        pw[strcspn(pw, "\r\n")] = 0;
    } else snprintf(pw, sizeof pw, "%s", argv[1]);
    const char *why = web_password_check(pw);
    if (why) { fprintf(stderr, "password: %s\n", why); return 2; }
    if (web_password_set(pw)) { fprintf(stderr, "password: could not write %s\n", WEB_PASSWORD_FILE); return 1; }
    memset(pw, 0, sizeof pw);
    puts("password: changed (web page and SSH user admin)");
    return 0;
}
