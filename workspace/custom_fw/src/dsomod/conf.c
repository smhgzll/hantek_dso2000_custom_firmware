/* tiny KEY=VALUE config files (shell compatible: comments with #) */
#include "dsomod.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    if (e - s >= 2 && (*s == '"' || *s == '\'') && e[-1] == *s) { e[-1] = 0; s++; }
    return s;
}

int conf_load(conf_t *c, const char *path)
{
    char line[256];
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#'); if (h) *h = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        conf_set(c, trim(line), trim(eq + 1));
    }
    fclose(f);
    return 0;
}

int conf_save(const conf_t *c, const char *path, const char *header)
{
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    if (header) fputs(header, f);
    for (int i = 0; i < c->n; i++) fprintf(f, "%s=%s\n", c->kv[i].key, c->kv[i].val);
    /* on the flash before it replaces the old file: a power cut leaves the
     * old or the new one, never an empty file */
    int bad = fflush(f) != 0 || ferror(f) || fsync(fileno(f)) != 0;
    if (fclose(f) || bad) { unlink(tmp); return -1; }
    if (rename(tmp, path)) return -1;
    sync();
    return 0;
}

const char *conf_get(const conf_t *c, const char *k, const char *def)
{
    for (int i = 0; i < c->n; i++) if (!strcmp(c->kv[i].key, k)) return c->kv[i].val;
    return def;
}

int panel_rb_swap(void)
{
    static int v = -1;
    if (v < 0) {
        conf_t c = {0};
        conf_load(&c, MAIN_CONF);
        v = conf_int(&c, "PANEL_RB_SWAP", 1) != 0;
    }
    return v;
}

long conf_int(const conf_t *c, const char *k, long def)
{
    const char *v = conf_get(c, k, NULL);
    return v && *v ? strtol(v, NULL, 0) : def;
}

void conf_set(conf_t *c, const char *k, const char *v)
{
    int i;
    for (i = 0; i < c->n; i++) if (!strcmp(c->kv[i].key, k)) break;
    if (i == c->n) {
        if (c->n >= (int)(sizeof c->kv / sizeof c->kv[0])) return;
        c->n++;
        snprintf(c->kv[i].key, sizeof c->kv[i].key, "%s", k);
    }
    snprintf(c->kv[i].val, sizeof c->kv[i].val, "%s", v);
}

void conf_set_int(conf_t *c, const char *k, long v)
{
    char b[24]; snprintf(b, sizeof b, "%ld", v); conf_set(c, k, b);
}

int conf_codes(const conf_t *c, const char *k, const char *def, int *out, int max)
{
    char buf[96]; int n = 0;
    snprintf(buf, sizeof buf, "%s", conf_get(c, k, def));
    for (char *t = strtok(buf, ", "); t && n < max; t = strtok(NULL, ", "))
        out[n++] = (int)strtol(t, NULL, 0);
    return n;
}
