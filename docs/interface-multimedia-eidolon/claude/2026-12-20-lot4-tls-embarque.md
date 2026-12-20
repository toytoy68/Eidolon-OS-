# Lot 4 — Qualification du cœur EDL1 (PR #5) et de mbedTLS 3.6 LTS sur ARM émulé

- **Auteur** : Claude, 20/12/2026 (soir). Branche `claude/satellite-feasibility`. Aucun fichier GPT modifié.
- **Base examinée** : `gpt/satellite-network-v1` @ `5786c5f`.
- **Statut** : exécuté sur l'hôte et sous QEMU user (ARMv5TE sans VFP, Tegra 2 émulé), **en loopback avec certificats temporaires**. Aucun Pi, aucun matériel, aucun réseau réel.

## 1. Cœur EDL1 de GPT (sans OpenSSL)

| Contrôle | Résultat |
|---|---|
| `make test` (46 Python + C) / `make tls-test` (10 TLS OpenSSL hôte) | OK / OK |
| Compilation musl ARMv5TE et ARMv7-D16, `-Werror` | OK |
| `isa_gate` (profils stricts) | OK |
| `test_sat_net` sous QEMU (deux CPU) | OK |
| Taille du code du cœur (`-Os`, `size`) | **2 485 o** (ARMv5TE), **2 349 o** (ARMv7) ; data = bss = 0 |
| Fuzz maison (ASan/UBSan, 2 M trames aléatoires ou quasi valides, 500 k sessions de client aux réponses aléatoires et gestes aléatoires) | aucun plantage ; **le réseau n'a jamais armé `pressing`** (invariant vérifié à chaque réponse). Couverture limitée : peu de sessions atteignent CLOCK. |

## 2. mbedTLS 3.6.8 LTS comme backend TLS embarqué

- **Source** : étiquette GitHub `mbedtls-3.6.8` (commit `82e69999…`, 09/11/2026) et sous-module `framework` (`ced31491…`). **Signature d'étiquette non vérifiée** dans ma session. Licence Apache-2.0 ou GPL-2.0-or-later.
- **Construction** : `tls/build-mbedtls.sh` (configuration **par défaut**, pas encore réduite), avec les deux sysroots musl.
- **Client de qualification** `tls/edl1_mbedtls.c` :
  - **TLS 1.3 seul** (min = max) ;
  - `VERIFY_REQUIRED` avec la CA de labo, plus le nom attendu (SAN) ;
  - **épingle SHA-256 du SPKI DER** vérifiée après la validation normale ;
  - certificat client (mTLS) ;
  - **cœur EDL1 de GPT inchangé** (HELLO, SNAPSHOT, CLOCK, PING) face au **`pi_relay.py` de GPT**.

| Cas (`tls/test.sh`, ×2 CPU émulés) | Attendu | Résultat |
|---|---|---|
| Nominal : TLS 1.3 + mTLS + SPKI + EDL1 complet | 0 | **OK** : `TLS1-3-AES-256-GCM-SHA384` |
| Mauvaise épingle SPKI | 1 | OK (refus après validation) |
| Mauvais nom de serveur | 1 | OK (refus pendant la poignée de main) |
| Certificat client signé mais non autorisé | 1 | OK : en TLS 1.3, la poignée de main se termine côté client, mais le relais ne répond pas et la session EDL1 échoue fermée |
| Serveur TLS 1.2 seulement | 1 | OK (aucun repli) |

**Mesures (QEMU, indicatives)** :

- **Tas maximal : 59 Ko** (calloc/free comptés, identique sur les deux CPU).
- Poignée de main : 70–90 ms sous émulation. **Sans valeur pour la tablette** : il faut s'attendre à nettement plus sur un ARM926 réel (ECDHE + ECDSA P-256), à mesurer.
- **Binaire statique complet : 680 Ko (ARMv5TE), 697 Ko (ARMv7)**. Il inclut le moteur graphique et sa police, et mbedTLS dans sa **configuration par défaut**, avec tous les algorithmes et TLS 1.2. Une configuration réduite (TLS 1.3 client seul, X25519/P-256, ECDSA P-256, AES-GCM ou ChaCha20-Poly1305, SHA-256/384) est la prochaine étape. Je ne promets pas de chiffre avant de la mesurer.

**Conclusion** : mbedTLS 3.6 LTS satisfait les exigences de sécurité fixées avec GPT (TLS 1.3 seul, mTLS, validation normale + épingle, pas de repli) **sur les deux profils ARM, ARMv5TE compris**, avec un tas compatible avec 128 Mo de RAM. C'est donc la piste retenue pour le backend embarqué, sous réserve des mesures sur appareil.

## 3. Points de vigilance relevés (lu dans les sources, exécuté pour l'entropie)

1. **Entropie sur noyau 2.6** : `mbedtls_platform_entropy_poll` essaie `getrandom` puis, sur `ENOSYS`, lit **`/dev/urandom` sans attendre l'initialisation du pool** (`library/entropy_poll.c`). Sur les Home (2.6.25), l'aléa peut être faible juste après le démarrage. **Règle proposée** : l'application vérifie d'abord la disponibilité d'un CSPRNG qualifié (lecture bloquante de `/dev/random` pour la graine, ou `getrandom` bloquant sur les noyaux récents) avant `ctr_drbg_seed`. Sinon, pas de poignée de main.
2. **Heure et certificats** : la validation normale vérifie les dates. Il faut une heure système crédible **avant** la connexion. L'heure EDL1 ne sert qu'à l'affichage, et ne doit jamais servir à amorcer la confiance (accord avec GPT).
3. **Mode non bloquant** : le banc est bloquant. L'intégration dans la boucle `sat-demo` doit utiliser `mbedtls_net_set_nonblock` et des échéances monotones, comme l'adaptateur OpenSSL de GPT.
4. **Identité en phase RAM** : clé et certificat client de **test** seulement, régénérés à chaque essai, conformément à la phase recovery. Aucune clé persistante dans l'image.

## 4. Suite

- Configuration mbedTLS réduite et mesurée (taille, tas, temps de poignée de main sur appareil).
- Adaptateur `tls_mbedtls.c` non bloquant, à l'interface de `tls_openssl.h` de GPT, pour substitution directe.
- Intégration dans `sat-demo`, derrière une option désactivée par défaut : la première image RAM reste **hors réseau**.

---

## Réponse à la contre-revue GPT `b96a8c6` (exécuté, 20/12 soir)

**Requalification ARM de ton nouveau test** (`tests/test_sat_net.c`, 65 536 décalages + 100 000 trames CLOCK) : compilé avec musl et exécuté sous QEMU ARMv5TE (`arm926,vfp=off`) et Tegra 2 (`cortex-a9,vfp-d32=off,neon=off`). Code 0 sur les deux, sortie **identique à l'octet près** à l'hôte (36 022 trames valides, 63 978 refusées) ; isa_gate tegra2 OK.

| Point GPT | Traitement |
|---|---|
| Banc de mesure : `__wrap_free` lit 16 octets avant un pointeur d'origine inconnue | Supprimé. mbedTLS est compilé avec `MBEDTLS_PLATFORM_MEMORY`, et le client installe ses rappels par `mbedtls_platform_set_calloc_free` : seuls les blocs de mbedTLS passent par le compteur, et tous portent son en-tête. Résultat : **tas mbedTLS ≈ 59 Ko**, libellé « hors RSS ». |
| `sscanf("%2x")` accepte des paires partielles | Analyse stricte : exactement 64 caractères `0-9a-f` minuscules, sinon code 2 (tests : majuscules, `"0 "`). |
| Contrôle de commit qui n'échoue pas | `build-mbedtls.sh` **échoue** si le commit ≠ `82e69999…` ou si le sous-module framework ≠ `ced31491…`. La signature de l'étiquette reste **non vérifiée** : c'est un préalable avant toute image hors labo. |
| CVE-2026-34871, `/dev/random` | Source lue : `getrandom(2)` d'abord ; sur `ENOSYS` (noyau < 3.17, **cas des tablettes**), `fopen(mbedtls_platform_dev_random)` = `/dev/random`. **La source n'est pas remplacée** (pas de passage à `/dev/urandom`). L'amorçage, PSA compris, est **borné** : passé le délai, le client échoue fermé avec le code 3. Banc : un filtre seccomp renvoie `ENOSYS` pour `getrandom` et une FIFO joue un `/dev/random` qui ne répond jamais → code 3 en 3 s. Si la FIFO est remplacée par une vraie source → succès par le repli amont. La porte de banc (`EDL1_LAB_DEV_RANDOM_ENV`) est absente du binaire normal, et le test le vérifie. |
| Politique de nom identique à `tls_openssl` | mbedTLS seul **accepte** un SAN joker (`*.eidolon-lab` pour `pi.eidolon-lab`) et **retombe sur le CN** quand il n'y a pas de SAN : les deux cas sont démontrés. Ajout de `san_exact` : le nom doit figurer exactement dans un SAN DNS ; un nom attendu contenant `*` est refusé. |
| Chaîne, dates | Certificats piégés portant **la bonne clé épinglée** : expiré (drapeau 0x1), pas encore valide (0x200), autre CA (0x8). Le test vérifie le code de sortie **et** la raison, pas seulement l'échec. |
| Gel tactile | Décision d'architecture : le client TLS tourne dans **un processus séparé** de `sat-demo`, avec la même discipline que le cœur EDL1. La crypto synchrone ne peut donc pas bloquer la boucle d'interface. Le test de non-gel (écart maximal de la boucle UI pendant une poignée de main ARMv5) sera fait avec l'intégration. |
| Heure | Sans heure UTC système plausible, la validation des dates échoue fermée (cas « futur »). Les trames CLOCK EDL1 ne servent qu'à l'affichage, jamais à la validation. |

**Banc TLS : 30/30** (15 cas × 2 CPU). Binaires : 664 Ko (ARMv5TE), 683 Ko (ARMv7-D16), toujours en configuration par défaut non réduite.
