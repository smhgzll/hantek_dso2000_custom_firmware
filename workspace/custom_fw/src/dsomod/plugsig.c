/* plugsig.c - Ed25519 signatures of plugin folders (docs/PLUGINS.md#signatures).
 *
 * A signed plugin has plugin.sig in its folder:
 *   key ed25519 <the public key, 64 hex digits>
 *   sig <the signature, 128 hex digits>
 * The signature is over the manifest of the folder's files (psig_manifest):
 * every file with its SHA-512 and whether dsomod makes it a program. A file
 * added, removed or changed after signing breaks it. The crypto is TweetNaCl
 * (public domain, docs/licenses/TweetNaCl.txt), unmodified.
 *
 * Built with -DPLUGSIG_MAIN it is the PC's tool (make plugin-sign):
 *   plugin-sign keygen NAME            NAME.key (secret, mode 600) and NAME.pub
 *   plugin-sign sign NAME.key DIR      writes DIR/plugin.sig
 *   plugin-sign verify DIR [KEY.pub..] checks DIR/plugin.sig (and the key)
 *   plugin-sign manifest DIR           prints what is signed
 */
#include "plugsig.h"
#include "tweetnacl.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* TweetNaCl's key generation needs it (the PC tool's keygen) */
void randombytes(unsigned char *b, unsigned long long n)
{
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    unsigned long long got = 0;
    while (fd >= 0 && got < n) {
        ssize_t r = read(fd, b + got, (size_t)(n - got));
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; break; }
        got += (unsigned long long)r;
    }
    if (fd >= 0) close(fd);
    if (got != n) { fprintf(stderr, "plugsig: no random numbers (/dev/urandom)\n"); _exit(1); }
}

void psig_hex(const unsigned char *b, size_t n, char *out)
{
    static const char H[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { out[2 * i] = H[b[i] >> 4]; out[2 * i + 1] = H[b[i] & 15]; }
    out[2 * n] = 0;
}

static int nib(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = tolower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* exactly 2n hex digits -> b; 0 ok */
int psig_unhex(const char *s, unsigned char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int h = nib((unsigned char)s[2 * i]), l = h < 0 ? -1 : nib((unsigned char)s[2 * i + 1]);
        if (h < 0 || l < 0) return -1;
        b[i] = (unsigned char)(h << 4 | l);
    }
    return isxdigit((unsigned char)s[2 * n]) ? -1 : 0;
}

int psig_exec_name(const char *rel)
{
    return !strcmp(rel, "event") || !strcmp(rel, "scpi") || !strcmp(rel, "measure") || !strncmp(rel, "bin/", 4);
}

/* ------------------------------------------------------------- the manifest */
typedef struct { char path[208]; int x; } ent_t;
typedef struct { ent_t *e; int n; size_t bytes; char *why; size_t wl; } walk_t;

static int name_ok(const char *s)
{
    if (!*s || *s == '.' || strlen(s) > 100) return 0;
    for (; *s; s++) if (!(isalnum((unsigned char)*s) || *s == '.' || *s == '_' || *s == '-')) return 0;
    return 1;
}

static int walk(const char *root, const char *rel, int depth, walk_t *w)
{
    char p[512];
    snprintf(p, sizeof p, "%s%s%s", root, *rel ? "/" : "", rel);
    DIR *d = opendir(p);
    if (!d) { snprintf(w->why, w->wl, "cannot read %.80s", *rel ? rel : "the folder"); return -1; }
    struct dirent *de;
    int rc = 0;
    while (!rc && (de = readdir(d))) {
        const char *nm = de->d_name;
        if (!strcmp(nm, ".") || !strcmp(nm, "..")) continue;
        if (!*rel && (!strcmp(nm, PSIG_FILE) || !strcmp(nm, ".dsomod"))) continue;
        char r[310], full[830];
        snprintf(r, sizeof r, "%.200s%s%.100s", rel, *rel ? "/" : "", nm);
        snprintf(full, sizeof full, "%s/%s", root, r);
        if (!name_ok(nm) || strlen(r) >= sizeof w->e[0].path) { snprintf(w->why, w->wl, "%.80s: not a plain file name", r); rc = -1; break; }
        struct stat st;
        if (lstat(full, &st)) { snprintf(w->why, w->wl, "cannot read %.80s", r); rc = -1; break; }
        if (S_ISDIR(st.st_mode)) {
            if (depth >= 8) { snprintf(w->why, w->wl, "%.80s: folders too deep", r); rc = -1; break; }
            rc = walk(root, r, depth + 1, w);
        } else if (S_ISREG(st.st_mode)) {
            if (w->n >= PSIG_MAX_FILES) { snprintf(w->why, w->wl, "more than %d files", PSIG_MAX_FILES); rc = -1; break; }
            w->bytes += (size_t)st.st_size;
            if (w->bytes > PSIG_MAX_BYTES) { snprintf(w->why, w->wl, "more than %u MB", PSIG_MAX_BYTES >> 20); rc = -1; break; }
            memcpy(w->e[w->n].path, r, strlen(r) + 1);       /* (its length is checked above) */
            w->e[w->n].x = (st.st_mode & 0111) || psig_exec_name(r);
            w->n++;
        } else { snprintf(w->why, w->wl, "%.80s: links and special files are not allowed", r); rc = -1; }
    }
    closedir(d);
    return rc;
}

static int by_path(const void *a, const void *b) { return strcmp(((const ent_t *)a)->path, ((const ent_t *)b)->path); }

static unsigned char *read_all(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > (off_t)PSIG_MAX_BYTES) { close(fd); return NULL; }
    size_t n = (size_t)st.st_size, got = 0;
    unsigned char *b = malloc(n + 1);
    while (b && got < n) {
        ssize_t r = read(fd, b + got, n - got);
        if (r <= 0) { if (r < 0 && errno == EINTR) continue; break; }
        got += (size_t)r;
    }
    close(fd);
    if (!b || got != n) { free(b); return NULL; }
    b[n] = 0;
    *len = n;
    return b;
}

char *psig_manifest(const char *dir, char *why, size_t wl)
{
    walk_t w = { calloc(PSIG_MAX_FILES, sizeof(ent_t)), 0, 0, why, wl };
    if (!w.e) { snprintf(why, wl, "out of memory"); return NULL; }
    if (walk(dir, "", 0, &w)) { free(w.e); return NULL; }
    if (!w.n) { snprintf(why, wl, "no files"); free(w.e); return NULL; }
    qsort(w.e, (size_t)w.n, sizeof *w.e, by_path);
    static const char HEAD[] = "dsomod-plugin-manifest 1\n";
    size_t cap = sizeof HEAD + (size_t)w.n * (2 + 129 + sizeof w.e[0].path + 1), o = 0;
    char *m = malloc(cap);
    if (!m) { snprintf(why, wl, "out of memory"); free(w.e); return NULL; }
    o += (size_t)snprintf(m, cap, "%s", HEAD);
    for (int i = 0; i < w.n; i++) {
        char p[820];
        snprintf(p, sizeof p, "%s/%s", dir, w.e[i].path);
        size_t len = 0;
        unsigned char *b = read_all(p, &len), h[64];
        if (!b) { snprintf(why, wl, "cannot read %.80s", w.e[i].path); free(m); free(w.e); return NULL; }
        crypto_hash(h, b, len);
        free(b);
        char hx[129];
        psig_hex(h, 64, hx);
        o += (size_t)snprintf(m + o, cap - o, "%c %s %s\n", w.e[i].x ? 'x' : '-', hx, w.e[i].path);
    }
    free(w.e);
    return m;
}

/* ------------------------------------------------------------- keys */
int psig_read_pub(const char *path, unsigned char pk[32])
{
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    char line[256];
    int rc = -1;
    while (rc && fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '#' || *s == '\n' || !*s) continue;
        if (strncmp(s, "ed25519 ", 8)) break;
        s += 8;
        while (*s == ' ') s++;
        rc = psig_unhex(s, pk, 32) ? -1 : 0;
        break;
    }
    fclose(f);
    return rc;
}

int psig_keys(const char *const dirs[], psig_key_t *out, int max)
{
    int n = 0;
    for (int k = 0; dirs[k]; k++) {
        DIR *d = opendir(dirs[k]);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d)) && n < max) {
            size_t l = strlen(e->d_name);
            if (e->d_name[0] == '.' || l < 5 || l - 4 >= sizeof out->name || strcmp(e->d_name + l - 4, ".pub")) continue;
            char p[300];
            snprintf(p, sizeof p, "%s/%s", dirs[k], e->d_name);
            struct stat st;
            if (lstat(p, &st) || !S_ISREG(st.st_mode)) continue;
            if (psig_read_pub(p, out[n].pk)) continue;
            snprintf(out[n].name, sizeof out[n].name, "%.*s", (int)(l - 4), e->d_name);
            snprintf(out[n].dir, sizeof out[n].dir, "%s", dirs[k]);
            n++;
        }
        closedir(d);
    }
    return n;
}

/* ------------------------------------------------------------- checking */
static int read_sig(const char *dir, unsigned char pk[32], unsigned char sig[64], char *why, size_t wl)
{
    char p[300];
    snprintf(p, sizeof p, "%s/" PSIG_FILE, dir);
    size_t len = 0;
    unsigned char *b = read_all(p, &len);
    if (!b) { snprintf(why, wl, "cannot read " PSIG_FILE); return -1; }
    int have = 0;
    for (char *ln = strtok((char *)b, "\n"); ln; ln = strtok(NULL, "\n")) {
        while (*ln == ' ' || *ln == '\t') ln++;
        size_t l = strlen(ln);
        while (l && (ln[l - 1] == '\r' || ln[l - 1] == ' ')) ln[--l] = 0;
        if (!*ln || *ln == '#') continue;
        if (!strncmp(ln, "key ed25519 ", 12) && !psig_unhex(ln + 12, pk, 32)) have |= 1;
        else if (!strncmp(ln, "sig ", 4) && !psig_unhex(ln + 4, sig, 64)) have |= 2;
        else { snprintf(why, wl, PSIG_FILE ": a line not understood"); free(b); return -1; }
    }
    free(b);
    if (have != 3) { snprintf(why, wl, PSIG_FILE ": needs a key line and a sig line"); return -1; }
    return 0;
}

/* 0: sig is pk's signature of m */
static int sig_ok(const unsigned char pk[32], const unsigned char sig[64], const char *m, size_t ml)
{
    unsigned long long smlen = 64 + ml, outl = 0;
    unsigned char *sm = malloc((size_t)smlen), *out = malloc((size_t)smlen);
    int rc = -1;
    if (sm && out) {
        memcpy(sm, sig, 64);
        memcpy(sm + 64, m, ml);
        rc = crypto_sign_open(out, &outl, sm, smlen, pk) ? -1 : 0;
    }
    free(sm);
    free(out);
    return rc;
}

void psig_check(const char *dir, const psig_key_t *keys, int nkeys, psig_res_t *r)
{
    memset(r, 0, sizeof *r);
    char p[300];
    struct stat st;
    snprintf(p, sizeof p, "%s/" PSIG_FILE, dir);
    if (lstat(p, &st)) { r->result = PSIG_NONE; snprintf(r->why, sizeof r->why, "not signed"); return; }
    unsigned char pk[32], sig[64];
    if (read_sig(dir, pk, sig, r->why, sizeof r->why)) { r->result = PSIG_ERR; return; }
    psig_hex(pk, 32, r->keyhex);
    char *m = psig_manifest(dir, r->why, sizeof r->why);
    if (!m) { r->result = PSIG_ERR; return; }
    int ok = !sig_ok(pk, sig, m, strlen(m));
    free(m);
    if (!ok) {
        r->result = PSIG_BAD;
        snprintf(r->why, sizeof r->why, "the signature does not match the files: changed after signing, or damaged");
        return;
    }
    for (int i = 0; i < nkeys; i++)
        if (!memcmp(keys[i].pk, pk, 32)) {
            r->result = PSIG_OK;
            snprintf(r->signer, sizeof r->signer, "%s", keys[i].name);
            return;
        }
    r->result = PSIG_UNTRUSTED;
    snprintf(r->why, sizeof r->why, "signed with a key that is not trusted (%.16s...)", r->keyhex);
}

/* ------------------------------------------------------------- the PC's tool */
#ifdef PLUGSIG_MAIN
static int write_new(const char *path, const char *text, int mode)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
    if (fd < 0) { fprintf(stderr, "plugin-sign: cannot make %s: %s\n", path, strerror(errno)); return -1; }
    size_t n = strlen(text);
    int bad = write(fd, text, n) != (ssize_t)n;
    if (close(fd) || bad) { fprintf(stderr, "plugin-sign: cannot write %s\n", path); return -1; }
    return 0;
}

static int keygen(const char *name)
{
    unsigned char pk[32], sk[64];
    char kp[300], pp[300], hx[129], txt[400];
    snprintf(kp, sizeof kp, "%s.key", name);
    snprintf(pp, sizeof pp, "%s.pub", name);
    crypto_sign_keypair(pk, sk);
    psig_hex(sk, 64, hx);
    snprintf(txt, sizeof txt, "# dsomod plugin signing key: keep it secret\ned25519-secret %s\n", hx);
    if (write_new(kp, txt, 0600)) return 1;
    psig_hex(pk, 32, hx);
    const char *base = strrchr(name, '/');
    snprintf(txt, sizeof txt, "ed25519 %s %s\n", hx, base ? base + 1 : name);
    if (write_new(pp, txt, 0644)) return 1;
    printf("%s (secret) and %s; key %.16s...\n", kp, pp, hx);
    return 0;
}

static int sign(const char *keyfile, const char *dir)
{
    size_t len = 0;
    unsigned char *b = read_all(keyfile, &len), sk[64], sm_sig[64];
    if (!b) { fprintf(stderr, "plugin-sign: cannot read %s\n", keyfile); return 1; }
    char *s = strstr((char *)b, "ed25519-secret ");
    int bad = !s || psig_unhex(s + 15, sk, 64);
    memset(b, 0, len);
    free(b);
    if (bad) { fprintf(stderr, "plugin-sign: %s is not a key from plugin-sign keygen\n", keyfile); return 1; }
    char why[160];
    char *m = psig_manifest(dir, why, sizeof why);
    if (!m) { fprintf(stderr, "plugin-sign: %s: %s\n", dir, why); return 1; }
    size_t ml = strlen(m);
    unsigned long long smlen = 0;
    unsigned char *sm = malloc(ml + 64);
    if (!sm) return 1;
    crypto_sign(sm, &smlen, (const unsigned char *)m, ml, sk);
    memcpy(sm_sig, sm, 64);
    free(sm);
    free(m);
    char pkh[65], sgh[129], txt[400], p[300];
    psig_hex(sk + 32, 32, pkh);
    psig_hex(sm_sig, 64, sgh);
    memset(sk, 0, sizeof sk);
    snprintf(txt, sizeof txt, "# dsomod plugin signature (docs/PLUGINS.md): over every file of the folder\n"
                              "key ed25519 %s\nsig %s\n", pkh, sgh);
    snprintf(p, sizeof p, "%s/" PSIG_FILE, dir);
    unlink(p);
    if (write_new(p, txt, 0644)) return 1;
    printf("signed %s with key %.16s...\n", dir, pkh);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "keygen")) return keygen(argv[2]);
    if (argc == 4 && !strcmp(argv[1], "sign")) return sign(argv[2], argv[3]);
    if (argc == 3 && !strcmp(argv[1], "manifest")) {
        char why[160];
        char *m = psig_manifest(argv[2], why, sizeof why);
        if (!m) { fprintf(stderr, "plugin-sign: %s\n", why); return 1; }
        fputs(m, stdout);
        free(m);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "verify")) {
        psig_key_t keys[16];
        memset(keys, 0, sizeof keys);
        int n = 0;
        for (int i = 3; i < argc && n < 16; i++) {
            if (psig_read_pub(argv[i], keys[n].pk)) { fprintf(stderr, "plugin-sign: %s is not a public key\n", argv[i]); return 2; }
            snprintf(keys[n].name, sizeof keys[n].name, "%.39s", argv[i]);
            n++;
        }
        psig_res_t r;
        psig_check(argv[2], keys, n, &r);
        switch (r.result) {
        case PSIG_OK: printf("good: signed by %s\n", r.signer); return 0;
        case PSIG_UNTRUSTED:
            printf("%s signature by key %.16s...%s\n", n ? "good" : "valid", r.keyhex, n ? ", which is not one of the keys given" : "");
            return n ? 1 : 0;
        case PSIG_NONE: printf("not signed\n"); return 1;
        default: printf("BAD: %s\n", r.why); return 1;
        }
    }
    fprintf(stderr, "usage: plugin-sign keygen NAME | sign NAME.key DIR | verify DIR [KEY.pub...] | manifest DIR\n");
    return 2;
}
#endif
