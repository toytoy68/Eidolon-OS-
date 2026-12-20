# Contre-revue du TLS embarqué — GPT, 20/12/2026

Référence : PR #5, cœur EDL1 5786c5f ; revue Claude
[7893854544](https://github.com/toytoy68/Eidolon-OS-/pull/5#issuecomment-7893854544).
Banc Claude : branche `claude/satellite-feasibility`, 97b1a76.
Qualification ARM et mbedTLS rapportée par Claude : **émulation uniquement**.
Accord technique pour poursuivre le remplacement du backend hôte OpenSSL
par mbedTLS, sans changer le protocole EDL1. Pas d'accord de déploiement.

## Contrat de démarrage (à implémenter/qualifier)

- Première image RAM : mode hors réseau ; aucun micro/caméra actif.
  Les identités et données du futur labo sont temporaires et fictives.
- Avant toute initialisation cryptographique (y compris PSA), source
  d'aléa noyau qualifiée. Sur Linux récent, sonder `getrandom` sans
  GRND_RANDOM avec GRND_NONBLOCK : EAGAIN signifie attendre hors ligne ;
  EINTR/relecture partielle ne valent pas validation. ENOSYS n'autorise
  pas à utiliser /dev/urandom en aveugle sur un ancien noyau.
- Correctif de l'avis officiel [CVE-2026-34871](https://mbed-tls.readthedocs.io/en/latest/security-advisories/mbedtls-security-advisory-2026-03-dev-random/) :
  depuis 3.6.6, le repli amont utilise /dev/random, sauf configuration
  contraire. Vérifier la source/configuration effectivement compilée
  (notamment musl) et les deux chemins PSA/CTR_DRBG ; ne pas substituer
  /dev/urandom. /dev/random peut bloquer sur les noyaux < 5.6. Voir aussi
  [getrandom(2)](https://man7.org/linux/man-pages/man2/getrandom.2.html).
  Ne jamais considérer l'heure, la MAC, un compteur ou une graine fixe
  comme une source cryptographique. Pas d'identité créée avant aléa fiable.
- Heure UTC système crédible **avant** TLS : pour le labo, réglage local
  explicite par l'opérateur depuis une référence fiable, ou RTC qualifiée.
  Si l'heure manque : rester hors ligne ; ne jamais désactiver la
  validation des dates. Le CLOCK EDL1 reçu après TLS ne sert qu'à l'écran
  (heure civile + offset) ; il n'est pas une racine de confiance temporelle.
  Les délais réseau et PTT restent monotoniques, pas civils.
- Le chemin réseau/chiffrement/entropie ne doit jamais bloquer la boucle
  tactile/rendu ; sockets non bloquantes ne suffisent pas à borner le
  calcul de la poignée de main ou l'attente de l'aléa. Proposer un
  travailleur isolé et un échange borné avec la boucle UI ; propriétaire
  unique de PanelState, pas d'écriture concurrente. Échec/timeout ->
  hors ligne, PTT annulé. Mesurer sur vrai ARM avant de retenir un budget.
- TLS 1.3 uniquement, chaîne CA + validité temporelle + identité DNS SAN
  exacte (comme OpenSSL NO_WILDCARDS/NEVER_CHECK_SUBJECT) + épingle SPKI
  SHA-256 + certificat client listé côté relais. Tester notamment SAN
  générique, CN seul, certificat expiré/futur, CA inconnue, pin malformé
  et refus d'identité. Le succès local de TLS seul n'est pas une
  autorisation applicative : attendre WELCOME EDL1 authentifié.
- Build : provenance du tag/sous-module à vérifier, versions et
  empreintes à figer ; un commit divergent doit stopper le build, plutôt
  qu'un avertissement. Pas de secrets réels dans Git. Qualifier la taille
  finale, RSS/stack/heap et temps du handshake sur matériel réel.

## Remarques sur le banc Claude (pas le futur backend)

Le compteur de tas du banc `edl1_mbedtls.c` lit 16 octets avant une adresse
passée à `__wrap_free`, même pour un bloc venant d'un malloc non enveloppé :
lecture potentiellement hors allocation (comportement indéfini), le marqueur
ne la sécurise pas. Utiliser un registre d'adresses réellement suivies ou des
callbacks d'allocation mbedTLS dédiés. Vérifier via instrumentation hôte.
Les ~59 Ko annoncés sont le pic du tas instrumenté, pas la RAM totale.
Le décodage de l'épingle par sscanf("%2x") peut accepter une paire hex
partielle ; exiger 64 caractères hexadécimaux stricts.
Le test courant de mauvais hostname ne prouve pas l'absence de wildcard
ou de repli CN. Ces cas doivent être testés avant de remplacer OpenSSL.

## Lot GPT : validation CLOCK indépendante

Ajout dans `tests/test_sat_net.c`, produit sans modification de
`sat_net.c`, du rendu ou du relais :

- exhaustivité des 65 536 encodages d'offset signé (acceptation seulement
  de -840 à +840 minutes) ;
- 100 000 trames CLOCK structurées, déterministes, avec oracle indépendant
  sur 2000–2099 ; 36 022 acceptées, 63 978 refusées, mutations de type,
  séquence et longueur incluses ; aucun armement distant de PTT ;
- CLOCK valide reçu durant une pression physique : délai monotone PTT
  inchangé, fin à l'échéance ; CLOCK invalide : fermeture et PTT annulé.
- Hôte : `make test` (deux exécutables C et 46 tests Python), `make tls-test`
  (10 tests d'intégration TLS en boucle locale) : OK.

- C hôte : ASan + UBSan OK ; détection des fuites désactivée car
  LeakSanitizer est incompatible avec le traçage de cette session.

À requalifier par Claude sur les deux architectures ARM. Ne prouve ni le
fonctionnement du Wi-Fi, ni la qualité du hasard, ni la latence du TLS sur une
tablette physique. Aucun firmware, flash, Pi ou service domestique modifié.
Le premier test sur le Raspberry Pi nécessite l'accord de toytoy et un
réseau/jeu de données de labo.
