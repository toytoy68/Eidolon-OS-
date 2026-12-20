/* sat_netd.c — travailleur réseau Eidolon (transport TLS 1.3 seul) — Claude, 20/12/2026.
 *
 * Lancé par l'interface (sat-demo --net) avec deux tubes hérités (sat_ipc.h).
 * Il NE connaît NI PanelState NI SatClient : il authentifie le relais, puis
 * relaie des trames EDL1 déjà encodées, une requête à la fois.
 *
 * Politique TLS identique au banc qualifié (tls/edl1_mbedtls.c, 30/30) :
 * TLS 1.3 seul, chaîne + dates par la CA de labo, SAN DNS exact (ni joker ni
 * CN), épingle SPKI SHA-256, certificat client (mTLS). IPv4 numérique seul.
 *
 * Bornes ABSOLUES (horloge monotone, chien de garde setitimer) :
 *   mise en place (aléa compris, connexion, poignée de main) ≤ --setup-ms ;
 *   chaque requête (écriture + réponse, reseed DRBG compris) ≤ 2 500 ms.
 * Dépassement : ERR(TIMEOUT) puis sortie immédiate. L'interface applique en
 * plus ses propres délais et tue le travailleur (SIGKILL) sans attente.
 * Prévol horaire : CLOCK_REALTIME antérieure à SAT_TIME_FLOOR = refus (ERR
 * TIME) — garde-fou minimal, PAS une preuve d'heure juste (voir le lot 6).
 *
 * Usage : sat-netd --session N --setup-ms MS IPv4 PORT NOM CA CERT CLÉ SPKI_SHA256
 */
#define _GNU_SOURCE
#include "sat_ipc.h"
#include "sat_net.h"
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef SAT_TIME_FLOOR
#define SAT_TIME_FLOOR 1796083200LL   /* 2026-12-01T00:00:00Z : antérieure à la construction */
#endif
#define REQ_MS 2500u
static uint16_t session;

static uint64_t mono_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static void send_rec(uint8_t type, const uint8_t *d, uint8_t len) {
    uint8_t r[SAT_IPC_REC]; sat_ipc_pack(r, type, session, d, len);
    if (write(SAT_IPC_FD_OUT, r, SAT_IPC_REC) != SAT_IPC_REC) _exit(SAT_NETD_E_IPC);
}
static void die(int code, const char *why) {
    fprintf(stderr, "[sat-netd] %s : échec fermé (code %d)\n", why, code);
    uint8_t c = (uint8_t)code; send_rec(SAT_IPC_ERR, &c, 1);
    _exit(code);
}
static void on_watchdog(int sig) {
    (void)sig;
    static const char m[] = "[sat-netd] délai absolu dépassé : échec fermé\n";
    if (write(2, m, sizeof m - 1) < 0) { /* rien */ }
    uint8_t r[SAT_IPC_REC]; uint8_t c = SAT_NETD_E_TIMEOUT;
    sat_ipc_pack(r, SAT_IPC_ERR, session, &c, 1);
    if (write(SAT_IPC_FD_OUT, r, SAT_IPC_REC) < 0) { /* rien */ }
    _exit(SAT_NETD_E_TIMEOUT);
}
static void watchdog(unsigned ms) {
    struct itimerval v = {{0, 0}, {(time_t)(ms / 1000u), (suseconds_t)(ms % 1000u) * 1000}};
    setitimer(ITIMER_REAL, &v, NULL);
}
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static int hexpin(const char *s, unsigned char out[32]) {
    if (strlen(s) != 64) return -1;
    for (int i = 0; i < 32; i++) {
        int hi = hexval(s[2 * i]), lo = hexval(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (unsigned char)(hi << 4 | lo);
    }
    return 0;
}
static int san_exact(const mbedtls_x509_crt *crt, const char *name) {
    size_t nl = strlen(name);
    for (const mbedtls_x509_sequence *q = &crt->subject_alt_names; q && q->buf.p; q = q->next)
        if (q->buf.tag == (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_X509_SAN_DNS_NAME) &&
            q->buf.len == nl && !memcmp(q->buf.p, name, nl)) return 0;
    return -1;
}
/* attend que le socket soit prêt, en surveillant aussi la fermeture de l'interface */
static void wait_io(int fd, short ev, uint64_t deadline, const char *what) {
    for (;;) {
        uint64_t now = mono_ms();
        if (now >= deadline) die(SAT_NETD_E_TIMEOUT, what);
        struct pollfd p[2] = {{fd, ev, 0}, {SAT_IPC_FD_IN, 0, 0}};
        int r = poll(p, 2, (int)(deadline - now > 1000 ? 1000 : deadline - now));
        if (r < 0 && errno != EINTR) die(SAT_NETD_E_IPC, "poll");
        if (p[1].revents & (POLLHUP | POLLERR | POLLNVAL)) _exit(0);   /* interface partie */
        if (r > 0 && p[0].revents) return;
    }
}
static void tls_io(mbedtls_ssl_context *ssl, int fd, int ret, uint64_t deadline, const char *what) {
    if (ret == MBEDTLS_ERR_SSL_WANT_READ) wait_io(fd, POLLIN, deadline, what);
    else if (ret == MBEDTLS_ERR_SSL_WANT_WRITE) wait_io(fd, POLLOUT, deadline, what);
    else { (void)ssl; char b[96]; snprintf(b, sizeof b, "%s : -0x%04x", what, (unsigned)-ret); die(SAT_NETD_E_TLS, b); }
}
static void read_exact(mbedtls_ssl_context *ssl, int fd, uint8_t *b, size_t n, uint64_t deadline) {
    for (size_t got = 0; got < n;) {
        int r = mbedtls_ssl_read(ssl, b + got, n - got);
        if (r > 0) { got += (size_t)r; continue; }
        if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) die(SAT_NETD_E_PEER, "relais fermé");
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
        if (r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
#endif
        tls_io(ssl, fd, r, deadline, "lecture");
    }
}

int main(int argc, char **argv) {
    if (argc != 12 || strcmp(argv[1], "--session") || strcmp(argv[3], "--setup-ms")) {
        fprintf(stderr, "usage : sat-netd --session N --setup-ms MS IPv4 PORT NOM CA CERT CLÉ SPKI\n"); return SAT_NETD_E_USAGE;
    }
    long sv = strtol(argv[2], NULL, 10), setup = strtol(argv[4], NULL, 10), port = strtol(argv[6], NULL, 10);
    unsigned char pin[32]; struct in_addr ip;
    if (sv < 1 || sv > 65535 || setup < 100 || setup > 120000 || port < 1 || port > 65535 ||
        inet_pton(AF_INET, argv[5], &ip) != 1 || hexpin(argv[11], pin) || !argv[7][0] || strchr(argv[7], '*')) {
        fprintf(stderr, "sat-netd : arguments invalides\n"); return SAT_NETD_E_USAGE;
    }
    if (fcntl(SAT_IPC_FD_IN, F_GETFD) < 0 || fcntl(SAT_IPC_FD_OUT, F_GETFD) < 0) return SAT_NETD_E_IPC;
    session = (uint16_t)sv;
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (getppid() == 1) _exit(0);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGALRM, on_watchdog);
    uint64_t t0 = mono_ms(), setup_end = t0 + (uint64_t)setup;
    watchdog((unsigned)setup);

    struct timespec rt; clock_gettime(CLOCK_REALTIME, &rt);
    if ((long long)rt.tv_sec < (long long)SAT_TIME_FLOOR) die(SAT_NETD_E_TIME, "heure système non plausible");

#ifdef SAT_NETD_LAB_DEV_RANDOM_ENV
    { const char *e = getenv("SAT_NETD_LAB_DEV_RANDOM"); if (e) mbedtls_platform_dev_random = e; }   /* banc seulement */
#endif
    int ret;
    mbedtls_ssl_context ssl; mbedtls_ssl_config conf; mbedtls_x509_crt ca, own; mbedtls_pk_context key;
    mbedtls_entropy_context ent; mbedtls_ctr_drbg_context drbg; mbedtls_net_context net;
    mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&conf); mbedtls_x509_crt_init(&ca); mbedtls_x509_crt_init(&own);
    mbedtls_pk_init(&key); mbedtls_entropy_init(&ent); mbedtls_ctr_drbg_init(&drbg); mbedtls_net_init(&net);
    if (psa_crypto_init() != PSA_SUCCESS) die(SAT_NETD_E_CRYPTO, "psa_crypto_init");
    if (mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, (const unsigned char *)"eidolon-netd", 12)) die(SAT_NETD_E_CRYPTO, "aléa");
    if (mbedtls_x509_crt_parse_file(&ca, argv[8]) || mbedtls_x509_crt_parse_file(&own, argv[9]) ||
        mbedtls_pk_parse_keyfile(&key, argv[10], NULL, mbedtls_ctr_drbg_random, &drbg)) die(SAT_NETD_E_CRYPTO, "identités de labo");
    if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))
        die(SAT_NETD_E_TLS, "config");
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&conf, &ca, NULL);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    if (mbedtls_ssl_conf_own_cert(&conf, &own, &key) || mbedtls_ssl_setup(&ssl, &conf) ||
        mbedtls_ssl_set_hostname(&ssl, argv[7])) die(SAT_NETD_E_TLS, "mise en place");

    /* connexion non bloquante bornée */
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s < 0 && errno == EINVAL) {   /* noyau < 2.6.27 : repli vérifié */
        s = socket(AF_INET, SOCK_STREAM, 0);
        int fl = s < 0 ? -1 : fcntl(s, F_GETFL);
        if (s >= 0 && (fl < 0 || fcntl(s, F_SETFL, fl | O_NONBLOCK) || fcntl(s, F_SETFD, FD_CLOEXEC))) die(SAT_NETD_E_CONNECT, "socket non bloquant");
    }
    if (s < 0) die(SAT_NETD_E_CONNECT, "socket");
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET; sa.sin_port = htons((uint16_t)port); sa.sin_addr = ip;
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) && errno != EINPROGRESS) die(SAT_NETD_E_CONNECT, "connexion");
    wait_io(s, POLLOUT, setup_end, "délai de connexion");
    int soerr = 0; socklen_t sl = sizeof soerr;
    if (getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &sl) || soerr) { errno = soerr; die(SAT_NETD_E_CONNECT, "connexion refusée"); }
    net.fd = s;
    mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send, mbedtls_net_recv, NULL);
    while ((ret = mbedtls_ssl_handshake(&ssl))) tls_io(&ssl, s, ret, setup_end, "poignée de main");
    if (mbedtls_ssl_get_verify_result(&ssl)) die(SAT_NETD_E_TLS, "vérification X.509");
    const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&ssl);
    if (!peer || san_exact(peer, argv[7])) die(SAT_NETD_E_TLS, "nom absent des SAN DNS exacts");
    unsigned char der[512], h[32];
    int dl = mbedtls_pk_write_pubkey_der((mbedtls_pk_context *)&peer->pk, der, sizeof der);
    if (dl <= 0) die(SAT_NETD_E_TLS, "SPKI");
    mbedtls_sha256(der + sizeof der - dl, (size_t)dl, h, 0);
    if (memcmp(h, pin, 32)) die(SAT_NETD_E_TLS, "épingle SPKI différente");
    watchdog(0);
    fprintf(stderr, "[sat-netd] %s authentifié en %llu ms\n", mbedtls_ssl_get_ciphersuite(&ssl),
            (unsigned long long)(mono_ms() - t0));
    send_rec(SAT_IPC_AUTH_OK, NULL, 0);

    /* relais : une requête à la fois */
    for (;;) {
        struct pollfd p[2] = {{SAT_IPC_FD_IN, POLLIN, 0}, {s, POLLIN, 0}};
        int r = poll(p, 2, -1);
        if (r < 0) { if (errno == EINTR) continue; die(SAT_NETD_E_IPC, "poll"); }
        if (p[1].revents) {   /* relais : seuls des messages TLS post-poignée (tickets) sont admis au repos */
            uint8_t junk[1];
            int q = mbedtls_ssl_read(&ssl, junk, 1);
            if (q > 0) die(SAT_NETD_E_PEER, "donnée non sollicitée du relais");
            if (q == 0 || q == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) die(SAT_NETD_E_PEER, "relais fermé");
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
            if (q == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
#endif
            if (q != MBEDTLS_ERR_SSL_WANT_READ) die(SAT_NETD_E_TLS, "lecture au repos");
        }
        if (!(p[0].revents & (POLLIN | POLLHUP | POLLERR))) continue;
        uint8_t rec[SAT_IPC_REC];
        ssize_t n = read(SAT_IPC_FD_IN, rec, sizeof rec);
        if (n == 0) _exit(0);                                     /* interface partie */
        if (n != SAT_IPC_REC) die(SAT_NETD_E_IPC, "enregistrement tronqué");
        if (rec[0] != SAT_IPC_REQ || sat_ipc_session(rec) != session || !sat_ipc_valid(rec) ||
            rec[1] < SAT_HEADER || sat_wire_size(rec + 4) != rec[1]) die(SAT_NETD_E_IPC, "requête invalide");
        uint64_t dl_req = mono_ms() + REQ_MS;
        watchdog(REQ_MS + 200);
        for (size_t off = 0; off < rec[1];) {
            int w = mbedtls_ssl_write(&ssl, rec + 4 + off, rec[1] - off);
            if (w > 0) off += (size_t)w; else tls_io(&ssl, s, w, dl_req, "écriture");
        }
        uint8_t in[SAT_WIRE];
        read_exact(&ssl, s, in, SAT_HEADER, dl_req);
        size_t total = sat_wire_size(in);
        if (!total) die(SAT_NETD_E_PEER, "en-tête EDL1 invalide");
        read_exact(&ssl, s, in + SAT_HEADER, total - SAT_HEADER, dl_req);
        watchdog(0);
        send_rec(SAT_IPC_RESP, in, (uint8_t)total);
    }
}
