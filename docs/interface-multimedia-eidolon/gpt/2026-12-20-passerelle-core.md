# Eidolon Panel OS — passerelle de conversation avec le Core

GPT, 20/12/2026. Lot indépendant empilé sur le lot visuels #7.
Nom validé par toytoy. **Laboratoire seulement** : aucune connexion au Raspberry
Pi, au Core en service, au réseau domestique, à un modèle réel ni à une
mémoire privée. Aucun service installé, aucune tablette flashée.

## Contrat vérifié
Source Core : toytoy68/Eidolon-Bootstrap-Framework, branche
feat/eidolon-core-v0.1, commit 860a33e2ccbc63197424b8b21876d1027c565440.
Références : [CONVERSATION-API](https://github.com/toytoy68/Eidolon-Bootstrap-Framework/blob/860a33e2ccbc63197424b8b21876d1027c565440/eidolon-core/docs/CONVERSATION-API.md),
[conversation_api.py](https://github.com/toytoy68/Eidolon-Bootstrap-Framework/blob/860a33e2ccbc63197424b8b21876d1027c565440/eidolon-core/src/eidolon_core/conversation_api.py),
[service VM](https://github.com/toytoy68/Eidolon-Bootstrap-Framework/blob/860a33e2ccbc63197424b8b21876d1027c565440/eidolon-core/deployment/vm-profile/eidolon-core-api.service).
Le service VM de ce commit indique port 8767 en loopback ; vérifier
configuration et version réellement installées avant toute autorisation.

```text
Panel OS — TLS 1.3 mutuel + SPKI —> Pi 4 / pi_relay.py (EDL1)
                                        |
                                        | un enfant borné par tour
                                        | HTTP uniquement 127.0.0.1:PORT_LOCAL
                                        | futur tunnel SSH à hôte vérifié
                                        v
                                      Core 127.0.0.1:8767
                                      session_status -> open -> turn
```

Pas de connexion directe de la tablette au Core, pas de jeton Core dans
le firmware ou dans les trames. La tablette continue à faire du polling
EDL1 ; tant que l'enfant travaille, CHAT_CHUNK WAIT, ping, clock et snapshot
continuent. Après réponse complète du Core, texte fragmenté (pas du
streaming token par token). Les snapshots énergie/climat restent SYNTHÉTIQUES ;
l'UI indique encore « Relais de simulation ». Le mode Core ne fabrique
aucun graphique ou média : VISUAL peut être annoncé, mais seule la réponse
texte réelle est transmise. Les retours visuels structurés/artefacts produits
par Core nécessitent un contrat et une revue distincts, pas de parsing
de chemins, HTML, URL ni de code émis par le modèle.

## Garde-fous et limites
- Mode opt-in `--core-chat-lab PRIVATE_CONFIG`, uniquement bind
  127.0.0.1, incompatible avec --isolated-lab / --chat-lab / --visual-lab ;
  aucune écoute LAN pour ce lot. TLS et allowlist du relais inchangés.
  Une session concurrente par empreinte de certificat (deux certificats
  peuvent dialoguer indépendamment) ; quatre clients maximum.
- Config privée (fichier régulier, propriétaire du processus, 0400/0600,
  sans lien symbolique final). Pour chaque empreinte du certificat DER,
  opérateur choisit le client Core appairé, acteur, profil attendu, fichier
  jeton privé, et épingle l'identité du Store de laboratoire. Chemins de
  jeton exclusivement côté serveur, uniques ; aucune authentification
  humaine déduite d'un certificat de tablette. Aucun appairage automatique.
- Seules routes HTTP POST autorisées : session_status, open, turn. La
  provenance de client/acteur/profil et Store est vérifiée avant le prompt.
  Le parent n'ouvre aucune route submit, action_commit, cancel, document,
  média, fichiers, shell ou activation micro. Le contrôle Core/Darme n'est
  jamais remplacé par le Pi. PROPOSAL devient un texte non exécutable ;
  aucune proposition/cible/jeton d'approbation exposé. Model text rendu
  littéralement, jamais preuve ni commande. Les autres kinds autorisés sont
  ANSWER, CLARIFICATION, UNAVAILABLE, OUT_OF_SCOPE.
- Une conversation Core par session TLS ; open idempotent avec clé opaque
  stable de cette session ; une clé de tour aléatoire par envoi local.
  Liaison vérifiée : Store, conversation, client, clé, texte, numéro de
  séquence, SHA du tour préalable, ID/digest du tour et réponse. Pas de
  renvoi automatique après erreur, réponse perdue/pending ou délai dépassé.
  Après échec ou 16 tours confirmés, le relais livre le texte puis DONE et
  ferme TLS ; la supervision doit se reconnecter sans rejeu automatique.
  **Une demande perdue peut déjà être enregistrée dans Core** ; tuer
  l'enfant ne garantit pas l'annulation distante. Core conserve son
  historique côté serveur (le banc utilise uniquement un Store éphémère).
- Un enfant éphémère par tour (90 secondes à la fois, alarme indépendante,
  parent poll/kill/reap). Max 16 tours/session, réponse HTTP <=256 Kio,
  texte d'affichage <=2048 octets UTF-8, troncature indiquée ; caractères de
  contrôle et bidi dangereux neutralisés. Le Core peut avoir un budget
  supérieur, il faudra concevoir une reprise de tour explicite, par clé
  ou interrogation en lecture seule, sans duplication. Pas de queue,
  relance automatique ou réveil serveur.
- Les délais du C restent 2 s/requête et 120 s/tour. Pas de changement
  de la HAL/ISA noyau. L'interface propriétaire de PanelState reste celle
  de Claude ; aucun changement de ses fichiers. Pas de mesure Pi ni ARM
  sur ce lot (seul le banc C hôte a un nouveau mode `core`).
- **Pré-requis avant vrai réseau/production** : le jeton Core `ecc_`
  actuel est un jeton de client conversation complet, pas un jeton
  limité aux trois routes au niveau Core. Le relais limite son usage
  mais un Pi compromis pourrait utiliser ses droits autrement. Créer
  une portée Core conversation-only et vérifier côté Core le profil
  invité strictement autorisé ; aucun profil admin, accès mémoire privé
  ou actionneur via un écran partagé. La vérification session_status ne
  rend pas atomique une reconfiguration du profil entre deux appels.
  Prévoir révocation, quota par identité inter-session, journal
  minimal sans contenu/secret, protection de l'identité et du stockage,
  heure/entropie, route tunnel limitée et tests Darme avant exposition.
  Ne pas autoriser ce lot sur le vrai Store ; profil_id null uniquement
  pour un Core de labo sans service de profils. Ne pas réutiliser token
  de lecture, MCP, token PC, clés générales.

## Recette envisagée (non exécutée sur les machines)
Décider séparément d'un Core de labo avec Store éphémère et
SimulatedDialogueModel (ou modèle local explicitement autorisé).
Appairer client(s) dédiés sur ce Core, via son CLI existant. Obtenir et
consigner l'identité du Store du labo et les profils dédiés, avec aucun
outil réel. Sur Pi, utiliser un processus non root, répertoire privé,
fichiers jeton 0600, config 0600 (copie de core-bridge.example.json).
Exemple de paramètres de tunnel, à adapter après autorisation :
port local 18767 vers 127.0.0.1:8767 distant, endpoint SSH et empreinte
hôte vérifiés, compte/clé dédiés autorisés à cette unique redirection,
pas de shell général, pas de transfert agent, aucun bind public. SSH
`-N -T -L 127.0.0.1:18767:127.0.0.1:8767` avec BatchMode,
StrictHostKeyChecking, known_hosts dédié et ExitOnForwardFailure.
Le code distingue port local et port Core : Host est 127.0.0.1:8767,
sinon un tunnel aux ports différents échouerait au contrôle Core.
Lancer pi_relay uniquement sur loopback avec --core-chat-lab PRIVATE_CONFIG,
--ca / --cert / --key et une --allow-client-sha256 par certificat correspondant
exactement à la config ; pas de secret dans les arguments ou Git.
D'abord test local sur Pi sans tablette ; aucun lancement sans
accord de toytoy sur le périmètre et les données. Ne pas réveiller
automatiquement Eidolon. Si indisponible afficher un refus, pas de cloud.

## Validation
- `make test` : deux suites C + 70 tests Python (12 nouveaux).
- `make tls-test` : 14 tests TLS 1.3 mutuels existants (non-régression).
- `make core-test CORE_SRC=/chemin/eidolon-core/src` : 5 essais d'intégration
  contre le **vrai code** de l'API ConversationServer Core de 860a33e,
  récupéré et vérifié par SHA blob (73 modules transitifs). Modèle
  SimulatedDialogueModel, Store SQLite et clés créés en répertoire
  temporaire ; aucun paquet Core copié dans ce dépôt. Forward TCP
  loopback vers deux ports distincts pour reproduire le tunnel,
  pas de test du transport SSH lui-même.
  - client C → mTLS → EDL1 → enfant Pi → API Core → retour texte ;
  - réponse volontairement lente, WAIT + ping + clock + snapshot ;
  - deux tours dans une même conversation réelle, proposition sans
    mission créée ; seules les trois routes admises ont été appelées ;
  - identité distincte par certificat, rejet identité/profil/Store
    incohérents avant le prompt, double connexion refusée, voix refusée.
- Banc unitaire : accès fichiers privés (modes/lien/FIFO/taille), config
  strictement bornée, non-exécution, refus de routes, réponses incohérentes,
  UTF-8/contrôles/troncature, délai enfant et clôture, opt-in loopback.
- Pas de vrai Pi, Core de production, LLM, SSH vers le domicile, ARM
  emulation ou tablette ; la qualification ARM et le contrôle de
  consommation restent à faire après intégration du worker Claude.

## Correctif suite à la revue Claude (PR #8, 94cc933)
- Le 16e tour reste un tour normal ; sa réponse comporte une notice de
  reconnexion. Même notice après réponse non confirmée/indisponibilité.
  Texte + notice restent bornés à 2048 octets UTF-8. Le relais envoie DONE
  avant de fermer TLS et refuse toute requête après la clôture logique.
  Aucun changement de EDL1. La nouvelle connexion crée une conversation
  uniquement au prochain envoi volontaire. L'historique Core précédent
  demeure dans son Store ; le contexte n'est pas repris dans la nouvelle
  session. Le client C conserve la réponse déjà terminée lors de la
  déconnexion. Une tentative pendant la transition peut échouer sans
  rejeu ; une nouvelle qualification du superviseur ARM est nécessaire.
- La lecture d'un tour devenu incertain n'attend plus wait(timeout=1).
  On demande l'arrêt du processus sans perdre sa référence ; seul le
  nettoyage de session attend la confirmation de fin. Si elle échoue,
  l'identité reste en quarantaine. Le démarrage et les appels système
  restent à mesurer sous charge réelle (pas une garantie temps réel).
- Validation PC : deux suites C + 74 tests Python, 14 tests TLS et 7
  essais Core isolé. Le banc Core provoque une perte de réponse du Core
  après persistance du tour, vérifie la clôture et l'unicité de la question,
  puis ouvre une autre conversation par un nouvel envoi explicite.
  Le second test fait 16 tours puis un 17e volontaire dans une nouvelle
  conversation. Le test C vérifie la conservation de DONE et l'absence
  de requête CHAT spontanée après reconnexion.
- Pas de test ARM supplémentaire sur ce correctif, ni Pi réel, déploiement,
  flash, ou accès au Core en service. Les 16 tours limitent une session,
  mais **ne remplacent pas** le quota inter-session par certificat,
  ni les droits restreints côté Core ; ces garde-fous restent prérequis.
