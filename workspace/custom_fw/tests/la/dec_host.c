/* dec_host.c - runs the scope's logic analyzer decoders (src/dsomod/la_decode.c)
 * on a PC for tests/la/check_vectors.py.
 *
 *   dec_host FILE.bin RATE DECODER       (DECODER as for dsomod la decode)
 *
 * One line per annotation: first sample, last sample, kind (data addr start
 * stop error), value, text; tab-separated. Exit status 1 when the decoder
 * refused the capture (the reason on stdout), 2 for a bad command line.
 */
#include "dsomod.h"
#include <stdio.h>
#include <stdlib.h>

/* la_dec_from_conf() is not used here */
long conf_int(const conf_t *c, const char *k, long def) { (void)c; (void)k; return def; }

int main(int argc, char **argv)
{
    static const char *const kind[] = { "data", "addr", "start", "stop", "error" };
    la_dec_cfg_t c;
    if (argc != 4 || la_parse_decoder(argv[3], &c)) {
        fprintf(stderr, "usage: dec_host FILE.bin RATE DECODER\n");
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    static uint8_t buf[1 << 22];
    uint32_t n = (uint32_t)fread(buf, 1, sizeof buf, f);
    fclose(f);
    int max = 20000;
    la_ann_t *a = calloc((size_t)max, sizeof *a);
    char err[160];
    int k = a ? la_decode(&c, buf, n, (uint32_t)strtoul(argv[2], NULL, 10), a, max, err, sizeof err) : -1;
    if (k < 0) { printf("%s\n", a ? err : "out of memory"); free(a); return 1; }
    for (int i = 0; i < k; i++)
        printf("%u\t%u\t%s\t%u\t%s\n", (unsigned)a[i].s, (unsigned)a[i].e,
               a[i].kind < 5 ? kind[a[i].kind] : "?", (unsigned)a[i].value, a[i].text);
    free(a);
    return 0;
}
