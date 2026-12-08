/* scpi.c - SCPI commands to phoenix through nograb.so (see pscpi.c).
 *
 *   dsomod scpi 'CMD' ['CMD'...]   run each, print the answers
 *   dsomod scpi                    read commands from stdin, one per line
 *
 * Works whatever the USB port is doing (WiFi dongle, stick, nothing): the
 * commands go to phoenix's own SCPI parser, as if they came over USB.
 */
#include "dsomod.h"
#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

#define SCPI_SOCK "dsomod-scpi"

static int read_full(int fd, void *p, size_t n, int timeout_ms)
{
    char *b = p;
    while (n) {
        struct pollfd pf = { fd, POLLIN, 0 };
        int r = poll(&pf, 1, timeout_ms);
        if (r <= 0) return -1;
        ssize_t k = read(fd, b, n);
        if (k <= 0) return -1;
        b += k; n -= (size_t)k;
    }
    return 0;
}

/* connection to nograb.so's SCPI socket; several commands may be sent on it */
int scpi_open(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return SCPI_NOSOCK;
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path + 1, SCPI_SOCK, strlen(SCPI_SOCK));
    socklen_t al = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(SCPI_SOCK));
    if (connect(fd, (struct sockaddr *)&a, al)) { close(fd); return SCPI_NOSOCK; }
    return fd;
}

static int ask_line(int fd, const char *line, size_t n, char **out, size_t *outlen, int timeout_ms);

/* one command on an open connection; the answer in *out (malloc'd, 0 ended) */
int scpi_ask(int fd, const char *cmd, size_t n, char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    while (n && (cmd[n - 1] == '\n' || cmd[n - 1] == '\r')) n--;
    char *line = malloc(n + 1);
    if (!line) return SCPI_FAIL;
    memcpy(line, cmd, n); line[n] = '\n';
    for (size_t i = 0; i < n; i++) if (line[i] == '\n' || line[i] == '\r') line[i] = ' ';
    int rc = ask_line(fd, line, n + 1, out, outlen, timeout_ms);
    free(line);
    return rc;
}

/* "HEAD #<d><len><data>\n": a command with a binary block (IEEE 488.2
 * definite length), sent as it is; nograb.so takes the block whole */
int scpi_ask_block(int fd, const char *head, const void *data, size_t dlen,
                   char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    char pre[96], num[16];
    int nd = snprintf(num, sizeof num, "%zu", dlen);
    int np = snprintf(pre, sizeof pre, "%s #%d%s", head, nd, num);
    if (np <= 0 || (size_t)np >= sizeof pre) return SCPI_FAIL;
    char *line = malloc((size_t)np + dlen + 1);
    if (!line) return SCPI_FAIL;
    memcpy(line, pre, (size_t)np);
    memcpy(line + np, data, dlen);
    line[np + dlen] = '\n';
    int rc = ask_line(fd, line, (size_t)np + dlen + 1, out, outlen, timeout_ms);
    free(line);
    return rc;
}

static int ask_line(int fd, const char *line, size_t n, char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    for (size_t at = 0; at < n; ) {
        ssize_t w = send(fd, line + at, n - at, MSG_NOSIGNAL);
        if (w <= 0) return SCPI_FAIL;
        at += (size_t)w;
    }
    size_t cap = 0, len = 0;
    char *buf = NULL;
    for (;;) {
        uint8_t h[4];
        if (read_full(fd, h, 4, timeout_ms)) { free(buf); return SCPI_TIMEOUT; }
        uint32_t k = h[0] | h[1] << 8 | h[2] << 16 | (uint32_t)h[3] << 24;
        if (!k) break;
        if (k > SCPI_MAX_ANSWER || len + k > SCPI_MAX_ANSWER) { free(buf); return SCPI_FAIL; }
        if (len + k + 1 > cap) {
            cap = (len + k + 1) * 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); return SCPI_FAIL; }
            buf = nb;
        }
        if (read_full(fd, buf + len, k, timeout_ms)) { free(buf); return SCPI_TIMEOUT; }
        len += k;
    }
    if (!buf) buf = calloc(1, 1);
    if (!buf) return SCPI_FAIL;
    buf[len] = 0;
    *out = buf; *outlen = len;
    return 0;
}

int scpi_call(const char *cmd, size_t n, char **out, size_t *outlen, int timeout_ms)
{
    *out = NULL; *outlen = 0;
    /* :PLUGin:NAME:... goes to the plugin (plugin.c), not to phoenix: port
     * 5025, the web page's SCPI and dsomod scpi all come through here */
    if (plugin_scpi(cmd, n, out, outlen)) {
        if (!*outlen) { free(*out); *out = NULL; }
        return 0;
    }
    int fd = scpi_open();
    if (fd < 0) return fd;
    int rc = scpi_ask(fd, cmd, n, out, outlen, timeout_ms);
    close(fd);
    if (!rc && !*outlen) { free(*out); *out = NULL; }     /* as before: no answer = NULL */
    return rc;
}

/* nograb.so's SCPI socket is there (phoenix 20250418 running with it) */
int scpi_available(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path + 1, SCPI_SOCK, strlen(SCPI_SOCK));
    int ok = !connect(fd, (struct sockaddr *)&a,
                      (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(SCPI_SOCK)));
    close(fd);
    return ok;
}

const char *scpi_strerror(int rc)
{
    return rc == SCPI_NOSOCK ? "SCPI not available: phoenix not running, or not phoenix 20250418 with dsomod's nograb.so" :
           rc == SCPI_TIMEOUT ? "no answer (timeout) - phoenix busy or not ready" : "SCPI error";
}

static int one(const char *cmd)
{
    char *ans; size_t n;
    int rc = scpi_call(cmd, strlen(cmd), &ans, &n, 5000);
    if (rc) { fprintf(stderr, "scpi: %s\n", scpi_strerror(rc)); return 1; }
    if (n) { fwrite(ans, 1, n, stdout); if (ans[n - 1] != '\n') putchar('\n'); }
    fflush(stdout);
    free(ans);
    return 0;
}

int cmd_scpi(int argc, char **argv)
{
    int rc = 0;
    if (argc > 1) {
        for (int i = 1; i < argc; i++) rc |= one(argv[i]);
        return rc;
    }
    char line[4096];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) rc |= one(line);
    }
    return rc;
}
