/* plugsig.h - Ed25519 signatures of plugin folders (plugsig.c, docs/PLUGINS.md).
 * No dsomod dependencies: plugsig.c is also the PC's signing tool
 * (cc -DPLUGSIG_MAIN plugsig.c tweetnacl.c -o plugin-sign). */
#pragma once
#include <stddef.h>

#define PSIG_FILE      "plugin.sig"          /* in the plugin's folder */
#define PSIG_KEYS_ETC  "/etc/dsomod/plugin-keys"           /* keys added on the scope */
#define PSIG_KEYS_FW   "/usr/share/dsomod/plugin-keys"     /* keys that came with dsomod */
#define PSIG_MAX_FILES 256
#define PSIG_MAX_BYTES (4u << 20)

enum { PSIG_OK, PSIG_NONE, PSIG_UNTRUSTED, PSIG_BAD, PSIG_ERR };

typedef struct {
    unsigned char pk[32];
    char name[40];       /* the key file's name without .pub */
    char dir[40];        /* the folder it is in */
} psig_key_t;

typedef struct {
    int result;          /* PSIG_... */
    char signer[40];     /* PSIG_OK: the trusted key's name */
    char keyhex[65];     /* the key in plugin.sig (OK, UNTRUSTED) */
    char why[120];       /* BAD, ERR: what is wrong */
} psig_res_t;

/* the file is one dsomod makes a program (event, scpi, measure, bin/...) */
int   psig_exec_name(const char *rel);
/* the manifest that is signed: "dsomod-plugin-manifest 1\n" and one line
 * "x|- SHA512HEX PATH\n" per file, sorted; plugin.sig and (top level)
 * .dsomod are left out. malloc'd; NULL with why on error */
char *psig_manifest(const char *dir, char *why, size_t wl);
/* the trusted keys of the key folders (NULL ended list); count */
int   psig_keys(const char *const dirs[], psig_key_t *out, int max);
/* reads "ed25519 HEX [comment]"; 0 ok */
int   psig_read_pub(const char *path, unsigned char pk[32]);
/* checks dir's plugin.sig against its files and the keys */
void  psig_check(const char *dir, const psig_key_t *keys, int nkeys, psig_res_t *r);
void  psig_hex(const unsigned char *b, size_t n, char *out);
int   psig_unhex(const char *s, unsigned char *b, size_t n);
