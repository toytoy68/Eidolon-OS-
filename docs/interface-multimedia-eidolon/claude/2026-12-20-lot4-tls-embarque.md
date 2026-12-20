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
