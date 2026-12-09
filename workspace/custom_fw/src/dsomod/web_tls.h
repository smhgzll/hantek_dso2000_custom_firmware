/* web_tls.h - HTTPS for dsomod web (web_tls.c, BearSSL) */
#ifndef WEB_TLS_H
#define WEB_TLS_H
#include <stddef.h>

#define TLS_DIR       CONF_DIR "/https"
#define TLS_KEY       TLS_DIR "/key.der"      /* made by the scope: EC P-256 (SEC1 DER) */
#define TLS_CERT      TLS_DIR "/cert.der"     /* made by the scope: self-signed */
#define TLS_OWN_CERT  TLS_DIR "/own.crt"      /* the user's own: PEM or DER, the chain in order */
#define TLS_OWN_KEY   TLS_DIR "/own.key"      /* the user's own key: PEM or DER, RSA or EC */

/* load the user's certificate, else the scope's own (made now if there is
 * none): 0 = ok, else why not in err */
int  tls_setup(char *err, size_t n);
const char *tls_fingerprint(void);         /* SHA-256 of the certificate, "AB:CD:..." */
const char *tls_source(void);              /* "own" or "self-made" */
/* the TLS process: runs the connections handed over on ctl (never returns) */
void tls_worker(int ctl);
/* hand one connection over: tcp (encrypted side), plain (the web server's
 * side of a socket pair); 0 = ok. The caller closes both afterwards. */
int  tls_hand(int ctl, int tcp, int plain);
/* dsomod web --cert [--new]: show (or make again) the certificate */
int  tls_cert_cmd(int renew);

/* the objects of a PEM file (or the one object of a DER file): name ("" for
 * DER) and the decoded bytes (malloc'd). Count (at most max), -1 when the file
 * cannot be read or is not well-formed PEM. mqtt.c reads its CA file so. */
typedef struct { char name[64]; unsigned char *der; size_t len; } tls_obj_t;
int  tls_file_objects(const char *path, tls_obj_t *o, int max);

#endif
