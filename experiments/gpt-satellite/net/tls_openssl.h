#ifndef EIDOLON_TLS_OPENSSL_H
#define EIDOLON_TLS_OPENSSL_H
/* Host qualification backend; replace with a qualified embedded TLS backend on ARM. */
#include "sat_net.h"
#include <openssl/ssl.h>
typedef struct {
    SSL_CTX *ctx;
    SSL *ssl;
    int fd,phase,awaiting;
    uint64_t deadline;
    size_t tx_n,tx_off,rx_n,rx_need;
    uint8_t tx[SAT_WIRE],rx[SAT_WIRE],pin[32];
} SatTls;
void sat_tls_init(SatTls*t);
void sat_tls_close(SatTls*t);
/* Numeric IPv4 only; exact certificate hostname, CA, client credentials and
 * SHA256 of server SPKI DER are mandatory. No bypass or plaintext fallback. */
int sat_tls_open(SatTls*t,const char*ip,int port,const char*name,const char*ca,
                 const char*cert,const char*key,const char*pin_hex,uint64_t now);
/* Called from event loop. 0 nothing, 1 authenticated, 2 complete response,
 * -1 failure (caller closes and marks panel offline). Never waits for socket. */
int sat_tls_step(SatTls*t,uint64_t now,SatFrame*out);
int sat_tls_queue(SatTls*t,const SatFrame*f,uint64_t deadline);
#endif
