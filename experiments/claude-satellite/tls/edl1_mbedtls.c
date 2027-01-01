/* edl1_mbedtls.c — qualification de mbedTLS 3.6 LTS comme backend TLS embarqué
 * du client EDL1 de GPT (PR #5) — Claude, 20/12/2026.
 *
 * Banc de LABORATOIRE uniquement (loopback, certificats temporaires) :
 *  - TLS 1.3 SEUL (min = max = 1.3), aucun repli ;
 *  - validation normale de la chaîne par la CA de labo + nom attendu (SAN) ;
 *  - épingle SHA-256 du SPKI DER du serveur, vérifiée APRÈS la validation normale ;
 *  - certificat client présenté (mTLS) ;
 *  - cœur EDL1 de GPT (sat_net.c) inchangé : HELLO, SNAPSHOT, CLOCK, PING ;
 *  - nom : SAN DNS exact exigé (joker et CN seul refusés, comme tls_openssl) ;
 *  - mesure du tas mbedTLS (rappels dédiés) et du temps de poignée de main.
 * Codes : 0 succès ; 1 échec fermé (dont refus attendu) ; 2 usage ;
 *         3 aléa indisponible dans le délai (amorçage borné).
 */
#define _GNU_SOURCE
#include "sat_net.h"
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ---------- comptage du tas mbedTLS ----------
 * Rappels dédiés (MBEDTLS_PLATFORM_MEMORY + mbedtls_platform_set_calloc_free) :
 * seuls les blocs alloués par mbedTLS passent ici, et tous ont notre en-tête.
 * Aucune lecture avant un pointeur d'origine inconnue (revue GPT b96a8c6).
 * Mesure = tas mbedTLS seul (hors libc, pile, RSS). */
static size_t heap_cur, heap_peak;
#define HDR 16u
static void *cnt_calloc(size_t n, size_t s) {
    if (s && n > (SIZE_MAX - HDR) / s) return NULL;
    size_t sz = n * s;
    unsigned char *p = calloc(1, sz + HDR);
    if (!p) return NULL;
    memcpy(p, &sz, sizeof sz);
    heap_cur += sz;
    if (heap_cur > heap_peak) heap_peak = heap_cur;
    return p + HDR;
}
static void cnt_free(void *q) {
    if (!q) return;
    unsigned char *p = (unsigned char *)q - HDR;
    size_t sz; memcpy(&sz, p, sizeof sz);
    heap_cur -= sz;
    free(p);
}

/* ---------- aléa ----------
 * mbedTLS 3.6.8 : getrandom(2), puis, si ENOSYS (noyau < 3.17, cas des
 * tablettes), fopen(mbedtls_platform_dev_random) = "/dev/random" par défaut
 * (CVE-2026-34871). On NE remplace PAS la source : sur un vieux noyau
 * /dev/random peut bloquer, donc l'amorçage est borné (fermé en échec, code 3)
 * et ce client tourne dans un processus séparé de l'interface. */
#ifndef EDL1_ENTROPY_TIMEOUT_S
#define EDL1_ENTROPY_TIMEOUT_S 20
#endif
static void entropy_timeout(int sig) {
    (void)sig;
    static const char m[] = "[edl1-mbedtls] aléa indisponible (amorçage bloqué) : échec fermé\n";
    if (write(2, m, sizeof m - 1) < 0) { /* rien */ }
    _exit(3);
}

static uint64_t mono_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;   /* majuscules, espaces, signes : refus (épingle canonique) */
}
static int hexpin(const char *s, unsigned char out[32]) {
    if (strlen(s) != 64) return -1;
    for (int i = 0; i < 32; i++) {
        int hi = hexval(s[2 * i]), lo = hexval(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (unsigned char)(hi << 4 | lo);
    }
    return 0;
}
/* Politique de nom identique à tls_openssl (GPT) : le nom attendu doit figurer
 * EXACTEMENT dans un SAN DNS ; jamais de joker, jamais le CN seul. mbedTLS
 * accepte les deux : vérification explicite après la validation normale. */
static int san_exact(const mbedtls_x509_crt *crt, const char *name) {
    size_t nl = strlen(name);
    if (!nl || strchr(name, '*')) return -1;
    for (const mbedtls_x509_sequence *q = &crt->subject_alt_names; q && q->buf.p; q = q->next) {
        if (q->buf.tag != (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_X509_SAN_DNS_NAME)) continue;
        if (q->buf.len == nl && !memcmp(q->buf.p, name, nl)) return 0;
    }
    return -1;
}
static void err(const char *what, int ret) {
    char b[128]; mbedtls_strerror(ret, b, sizeof b);
    fprintf(stderr, "[edl1-mbedtls] %s : -0x%04x %s\n", what, (unsigned)-ret, b);
}
static int read_exact(mbedtls_ssl_context *ssl, unsigned char *b, size_t n) {
    size_t got = 0;
    while (got < n) {
        int r = mbedtls_ssl_read(ssl, b + got, n - got);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
        if (r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
#endif
        if (r <= 0) { err("lecture", r); return -1; }
        got += (size_t)r;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 8) {
        fprintf(stderr, "usage : %s HÔTE PORT NOM CA CERT_CLIENT CLÉ_CLIENT SPKI_SHA256\n", argv[0]);
        return 2;
    }
    unsigned char pin[32];
    if (hexpin(argv[7], pin)) { fputs("épingle : 64 chiffres hexadécimaux minuscules\n", stderr); return 2; }
    if (strchr(argv[3], '*')) { fputs("nom attendu : pas de joker\n", stderr); return 2; }
    mbedtls_platform_set_calloc_free(cnt_calloc, cnt_free);
#ifdef EDL1_LAB_DEV_RANDOM_ENV
    /* banc seulement : simuler un /dev/random bloquant (jamais en image) */
    { const char *e = getenv("EDL1_LAB_DEV_RANDOM"); if (e) mbedtls_platform_dev_random = e; }
#endif
    signal(SIGALRM, entropy_timeout);
    alarm(EDL1_ENTROPY_TIMEOUT_S);
    signal(SIGPIPE, SIG_IGN);
    int rc = 1, ret;
    mbedtls_net_context net; mbedtls_ssl_context ssl; mbedtls_ssl_config conf;
    mbedtls_x509_crt ca, own; mbedtls_pk_context key;
    mbedtls_entropy_context ent; mbedtls_ctr_drbg_context drbg;
    mbedtls_net_init(&net); mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&ca); mbedtls_x509_crt_init(&own); mbedtls_pk_init(&key);
    mbedtls_entropy_init(&ent); mbedtls_ctr_drbg_init(&drbg);
    if ((ret = psa_crypto_init()) != PSA_SUCCESS) { fprintf(stderr, "psa_crypto_init %d\n", ret); goto out; }
    if ((ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, (const unsigned char *)"eidolon-edl1", 12))) { err("aléa", ret); goto out; }
    alarm(0);   /* amorçage terminé */
    if ((ret = mbedtls_x509_crt_parse_file(&ca, argv[4]))) { err("CA", ret); goto out; }
    if ((ret = mbedtls_x509_crt_parse_file(&own, argv[5]))) { err("certificat client", ret); goto out; }
    if ((ret = mbedtls_pk_parse_keyfile(&key, argv[6], NULL, mbedtls_ctr_drbg_random, &drbg))) { err("clé client", ret); goto out; }
    if ((ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))) { err("config", ret); goto out; }
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);   /* TLS 1.3 seul, aucun repli */
    mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);         /* validation normale obligatoire */
    mbedtls_ssl_conf_ca_chain(&conf, &ca, NULL);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    if ((ret = mbedtls_ssl_conf_own_cert(&conf, &own, &key))) { err("mTLS", ret); goto out; }
    if ((ret = mbedtls_ssl_setup(&ssl, &conf))) { err("setup", ret); goto out; }
    if ((ret = mbedtls_ssl_set_hostname(&ssl, argv[3]))) { err("nom", ret); goto out; }
    if ((ret = mbedtls_net_connect(&net, argv[1], argv[2], MBEDTLS_NET_PROTO_TCP))) { err("connexion", ret); goto out; }
    mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send, mbedtls_net_recv, NULL);

    uint64_t t0 = mono_ms();
    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            err("poignée de main", ret);
            uint32_t fl = mbedtls_ssl_get_verify_result(&ssl);
            if (fl && fl != (uint32_t)-1) {
                char vb[256]; mbedtls_x509_crt_verify_info(vb, sizeof vb, "  ", fl);
                fprintf(stderr, "[edl1-mbedtls] drapeaux X.509 0x%x\n%s", (unsigned)fl, vb);
            }
            goto out;
        }
    }
    uint64_t t_hs = mono_ms() - t0;
    if ((ret = (int)mbedtls_ssl_get_verify_result(&ssl)) != 0) { fprintf(stderr, "vérification 0x%x\n", ret); goto out; }
    /* épingle SPKI, en plus de la validation normale */
    const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&ssl);
    if (!peer) { fputs("pas de certificat serveur\n", stderr); goto out; }
    if (san_exact(peer, argv[3])) { fputs("[edl1-mbedtls] nom absent des SAN DNS exacts (joker/CN refusés)\n", stderr); goto out; }
    unsigned char der[512], h[32];
    int dl = mbedtls_pk_write_pubkey_der((mbedtls_pk_context *)&peer->pk, der, sizeof der);
    if (dl <= 0) { err("SPKI", dl); goto out; }
    mbedtls_sha256(der + sizeof der - dl, (size_t)dl, h, 0);
    if (memcmp(h, pin, 32)) { fputs("[edl1-mbedtls] épingle SPKI différente : refus\n", stderr); goto out; }
    printf("TLS %s %s authentifié en %llu ms\n", mbedtls_ssl_get_version(&ssl), mbedtls_ssl_get_ciphersuite(&ssl),
           (unsigned long long)t_hs);

    /* cœur EDL1 de GPT, inchangé */
    PanelState st; SatClient c; panel_init(&st, 0); sat_client_init(&c, &st);
    uint64_t now = mono_ms(); sat_client_start(&c, now);
    int pongs = 0;
    for (int steps = 0; steps < 50; steps++) {
        SatFrame f; uint8_t w[SAT_WIRE];
        now = mono_ms();
        int n = sat_client_next(&c, now, &f);
        if (n < 0) { fputs("cœur EDL1 : fermeture\n", stderr); goto out; }
        if (n == 0) {
            if (c.ready && c.have_snapshot && c.have_clock && pongs) break;
            struct timespec d = {0, 50000000}; nanosleep(&d, NULL); continue;
        }
        size_t len = sat_encode(&f, w);
        if (!len) goto out;
        for (size_t off = 0; off < len;) {
            int r = mbedtls_ssl_write(&ssl, w + off, len - off);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0) { err("écriture", r); goto out; }
            off += (size_t)r;
        }
        uint8_t in[SAT_WIRE];
        if (read_exact(&ssl, in, SAT_HEADER)) goto out;
        size_t total = sat_wire_size(in);
        if (!total || read_exact(&ssl, in + SAT_HEADER, total - SAT_HEADER)) { fputs("trame invalide\n", stderr); goto out; }
        SatFrame resp; unsigned type = c.pending;
        if (sat_decode(in, total, &resp) || sat_client_accept(&c, mono_ms(), &resp)) { fputs("réponse refusée\n", stderr); goto out; }
        if (type == SAT_SNAP_GET) printf("snapshot solaire=%d maison=%d batterie=%d alertes=%d\n", st.solar_w, st.house_w, st.battery_pct, st.alerts);
        if (type == SAT_CLOCK_GET) { PanelClock k; if (!panel_clock_read(&st, &k)) printf("horloge %04d-%02d-%02d %02d:%02d décalage %d min\n", k.year, k.month, k.day, k.hour, k.minute, c.utc_offset_minutes); }
        if (type == SAT_PING) pongs++;
    }
    if (c.ready && c.have_snapshot && c.have_clock && pongs) rc = 0;
    mbedtls_ssl_close_notify(&ssl);
out:
    printf("tas mbedTLS maximal %zu octets (hors RSS)\n", heap_peak);
    mbedtls_net_free(&net); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&ca); mbedtls_x509_crt_free(&own); mbedtls_pk_free(&key);
    mbedtls_ctr_drbg_free(&drbg); mbedtls_entropy_free(&ent); mbedtls_psa_crypto_free();
    if (rc) fputs("[edl1-mbedtls] échec fermé\n", stderr);
    return rc;
}
