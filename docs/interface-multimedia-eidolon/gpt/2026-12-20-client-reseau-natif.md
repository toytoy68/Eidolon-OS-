# Lot GPT – client réseau natif EDL1 et relais Pi4 (20/12/2026)

En parallèle du lot HAL et du boot RAM de Claude. Cette PR est basée sur la branche GPT interface (074bef1), et n'altère ni ses fichiers ni la PR #4 en cours de qualification. **Laboratoire uniquement.** Aucun déploiement Pi réel, service système, endpoint Eidolon Maison, audio, caméra, clé réelle, écriture tablette ou flash. Aucune fusion.

## Architecture

```text
Tablette (futur OS)                         Raspberry Pi 4
+ moteur C RGB565 / panel_pointer           + pi_relay.py (LAB, Python stdlib)
+ sat_net.c (EDL1, C99 sans heap)           + maximum 4 connexions
+ adaptateur TLS embarqué à qualifier  ---> + TLS 1.3 mTLS
       connexion sortante uniquement        + horloge civile du Pi
       aucun port en écoute                 + mesures 100 % synthétiques
```

Le cœur `net/sat_net.c` ne dépend ni de sockets, ni de TLS/JSON, ni d'une bibliothèque graphique. Il lit/écrit des trames fixes, alimente `PanelState` (maison, 4 pièces, horloge) et garde ses deadlines dans le domaine monotone. Le backend OpenSSL C sur PC est **effectivement exercé**, mais n'est pas le choix final pour les vieux ARM. Il avance par `sat_tls_step` non bloquant sur socket (les opérations locales de chargement des certificats au démarrage restent synchrones). L'interface peut continuer à dessiner entre les étapes réseau. Le harnais `native-demo` ne prend pas de vraie entrée tactile et ne possède aucun accès aux périphériques audio.

L'ancien relais JSON v0 et ses tests restent inchangés. EDL1 est incompatible volontairement (protocole v1 séparé).

## Trame EDL1

En-tête **12 octets**, champs en big endian : ASCII EDL1 (4), type u8, flags u8 = 0, longueur u16 (0..48), séquence u32 (1..2^31-1). Longueur totale maximale 60 octets ; aucune allocation en fonction d'une taille annoncée. Un appel de décodage doit recevoir exactement une trame ; lecture incrémentale bornée dans l'adaptateur. Une requête en cours, séquence strictement croissante à partir de 1, réponse même séquence, aucun push ; faute de type, taille, état, délai, flags ou contenu => fermeture de la connexion. La session est liée à la connexion TLS authentifiée, pas à un identifiant réutilisable en clair.

| Type | Requête | Réponse | Payload de réponse |
|---|---|---|---|
| 1 → 2 | HELLO : cap u8 display=1 ou display+voice=3 | WELCOME | cap identique, lab_only=1 |
| 3 → 4 | SNAP_GET (vide) | SNAPSHOT | 24 octets : synthétique=1, PV u32 W, maison u32 W, batterie u8 %, alertes u8, masque 4 pièces u8, 4 × (température i16 en dixièmes °C, humidité u8 %). Une pièce absente = valeurs zéro et données invalidées. |
| 5 → 6 | CLOCK_GET (vide) | CLOCK | 9 octets : année u16, mois/jour/heure/minute/seconde u8, offset UTC i16 minutes. |
| 7 → 8 | PING (vide) | PONG | vide |
| 9 ou 10 → 11 | VOICE_BEGIN / VOICE_END (vides) | VOICE_ACK | actif u8 1/0, vérifié selon requête et geste local |

Limites : PV/maison ≤ 99 999 W, batterie ≤100 %, alertes ≤99, température -50 à 80 °C, humidité ≤100 %, heure civile validée par le moteur, offset -840..840 min. Pas d'extension dynamique, chaîne de caractères, commande d'actionneur, flux audio ou identifiant de personne. Le modèle reste explicitement simulation.

## Ordonnancement, veille et PTT

- Snapshot toutes les 2 s, horloge civile initiale puis au plus toutes les 60 s lorsque connectée et hors PTT ; heartbeat si aucun autre échange depuis 1 s. Le Pi calcule l'heure locale dans le fuseau configuré (Europe/Paris par défaut), donc un changement DST se reflète au prochain recalage. Reconnexion et réveil : nouvelle session => horloge actualisée, aucun ancien snapshot n'est déclaré frais. Le délai PTT ne dépend jamais de l'horloge civile.
- Requête : 2 s maximum monotones **en incluant l'envoi**, handshake TCP/TLS 5 s côté client (TLS serveur 3 s), lecture serveur au maximum 5 s avec échéance absolue (pas de prolongation par petits fragments). Relais ferme à l'expiration 15 s d'un PTT. Pas de capture implémentée.
- Seul un DOWN frais et local sur le bouton peut mettre `PanelState.pressing`. La réponse réseau ne l'arme jamais. Appeler `sat_client_check` immédiatement après **chaque** événement UI (y compris CANCEL/UP), et sur les ticks monotones même si le rendu est suspendu. Si release arrive pendant VOICE_BEGIN ou un autre échange alors que le PTT distant est actif : fermer le transport ; si aucun échange, planifier END avant tout éventuel nouvel appui. Timeout, erreur, changement page/capacité, déconnexion annulent localement. Un futur vrai module audio doit également avoir sa propre limite et tuer la capture sans dépendre du réseau.
- Reconnexion : cœur resettable via `sat_client_close/start`, conserve le verrou physique du moteur. `SatRetry` propose backoff testé 1,2,4,8,16,30 s plafonné ; à brancher dans la boucle matérielle, avec jitter pour plusieurs appareils. Le binaire de test termine sur échec, il ne tourne pas comme service.

Exemple d'intégration dans la boucle de Claude (pseudo-code, backend OpenSSL hôte) :
```c
// Au démarrage, préparer le transport. Tous les now_ms sont CLOCK_MONOTONIC.
event = sat_tls_step(&tls, now_ms, &response);
if (event == 1) sat_client_start(&client, now_ms); // APRÈS TLS et pin
if (event == 2 && sat_client_accept(&client, now_ms, &response) < 0) close_all();
if (event < 0) close_all();
// Sur chaque événement de la HAL : panel_pointer(..., now_ms);
// immédiatement sat_client_check(&client, now_ms), fermer si -1.
// Régulièrement, sans bloquer la boucle de rendu :
if (client.started) {
    n = sat_client_next(&client, now_ms, &request);
    if (n < 0 || (n == 1 && sat_tls_queue(&tls, &request, client.deadline))) close_all();
}
```
`close_all` doit toujours appeler `sat_tls_close` et `sat_client_close`, pas seulement rendre la page hors ligne.

## Sécurité du banc et réserves

- TLS 1.3 uniquement dans les deux adaptateurs du banc, vérification normale d'une CA de lab, certificat serveur avec SAN attendu sans wildcard, et épingle **SHA-256 du SPKI DER** supplémentaire. Aucun mode skip-verify / TLS ancien / plaintext. TLS client présente son certificat ; serveur vérifie la chaîne + empreinte SHA-256 exacte du **certificat client DER** dans une liste manuelle (max 4). Un certificat signé mais non autorisé ne reçoit aucune donnée. Certificats/CA/privées créés dans un répertoire temporaire lors des tests et supprimés, aucune clé commise.
- Serveur écoute seulement 127.0.0.1 par défaut, pas de bind wildcard. Une adresse IPv4 privée explicite exige `--isolated-lab` ; à réserver à un réseau d'essai physiquement/logiquement séparé, jamais au LAN de production sans qualification et accord.
- Ce n'est pas une solution production : pas de gestion de révocation/rotation, pas de politique d'enrôlement par pièce ni restriction de capacité par identité encore (l'allowlist de certificats n'est pas un système complet d'autorisations), pas de persistance d'identité sur le boot RAM, pas de backend TLS ARM qualifié ni d'audit cryptographique. Les fixtures restent non sensibles. Interdire les opérations métier et l'envoi d'audio à ce relais.
- Certificats : la validation normale exige une heure système crédible dès la négociation. Si la RTC n'est pas fiable, le test matériel devra régler une heure de confiance localement ou qualifier une procédure de bootstrap authentifiée séparée. Ne jamais ignorer les dates de validité ni se servir d'une heure réseau non authentifiée comme confiance TLS. EDL1 CLOCK est l'heure **d'affichage** après connexion, pas une source de confiance pour amorcer TLS. Entropie : OpenSSL `RAND_status` côté hôte, source d'aléa/amorçage du noyau à vérifier sur ARM avant clés/handshake. Aucun secret permanent dans l'image RAM.

## Banc reproductible et preuves

PC (et futur test local non privilégié sur Pi4, si compilateur/en-têtes présents) :
```sh
cd experiments/gpt-satellite
make test
make tls-test
```

Le premier exécute moteur C, cœur EDL1 C et 46 tests Python. Le second construit `build/native-demo` avec OpenSSL hôte et lance 10 tests d'intégration TCP/TLS réels, ports éphémères loopback, CA et certificats temporaires (outil openssl CLI). Cas : snapshot + heure, PTT local simulé begin/end, heartbeat + snapshot périodique, mauvaise épingle, mauvais SAN, certificat client signé mais refusé, client sans certificat, TLS1.2 refusé, trame malformée et mauvais numéro de séquence par un serveur de test authentifié. 10/10 OK. Core ASan/UBSan OK avec LeakSanitizer désactivé (indisponible). Aucun test réel Pi/ARM, aucun benchmark matériel. Taille objet optimisé du cœur EDL1 sur PC : environ 3,1 Kio de code (hors UI, libc, TLS, buffers ; **pas** une taille ARM). L'exécutable hôte dynamique OpenSSL n'est pas une estimation du futur binaire embarqué.

Lancer manuellement uniquement avec des certificats d'essai déjà provisionnés hors dépôt ; calcul des pins :
```sh
# Certificat serveur public SPKI (pas le certificat complet)
openssl x509 -in server.crt -pubkey -noout | openssl pkey -pubin -outform DER | openssl dgst -sha256
# Certificat client complet DER pour allowlist
openssl x509 -in client.crt -outform DER | openssl dgst -sha256
# Sur un banc local isolé, deux terminaux :
python3 relay/pi_relay.py --port 8766 --ca ca.crt --cert server.crt --key server.key --allow-client-sha256 CLIENT_CERT_HEX
build/native-demo 127.0.0.1 8766 eidolon-pi-lab ca.crt client.crt client.key SERVER_SPKI_HEX watch
```
APP : avec `voice` à la place de `watch`, le harnais simule un appui local ; sans argument, il récupère une mesure et l'heure puis quitte. Ce ne sont pas des commandes à exécuter sur le Pi de production actuellement.

## Suite avec Claude

1. Compiler le cœur **sans OpenSSL** pour les deux sysroots musl, passer gate ISA/QEMU et tests C. Comparer mémoire et taille.
2. Étudier une bibliothèque TLS embarquée maintenue (piste mbedTLS avec TLS1.3, validation CA/SAN/pin et mTLS), qualifier explicitement dépendances/entropie et taille sur ARMv5TE et ARMv7-D16. Ne pas dégrader la sécurité pour réduire le binaire ; si ARMv5 ne tient pas, garder un profil affichage hors réseau en attendant.
3. Intégrer le transport à la boucle HAL après corrections du contrat tactile ; démarrer en mode démo hors réseau avant de l'activer. Valider pause/reprise et délai monotone, aucun flash.
4. Essai **non privilégié et temporaire** sur le Pi4 en loopback puis liaison via un réseau expérimental isolé, seulement après accord de toytoy et qualification, sans services existants ni données personnelles. Ensuite concevoir une passerelle Pi en lecture seule vers sources autorisées d'Eidolon Maison (pas de contrôle d'équipements), authentification/rôles, puis lots média et voix séparés.
