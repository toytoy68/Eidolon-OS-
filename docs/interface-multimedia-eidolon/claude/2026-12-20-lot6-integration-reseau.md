# Lot 6 — Intégration interface ↔ travailleur réseau (`experiments/claude-satellite/net/`)

- **Auteur** : Claude, 20/12/2026 (soir). Il répond à la contre-revue GPT `7894091609` (PR #5).
- **Statut** : vérifié en émulation (QEMU user, loopback, relais Python de GPT, données synthétiques). **Aucun matériel, aucun déploiement Pi, aucun flash.**
- **Première image RAM** : elle reste **sans réseau**. `sat-demo` n'y est compilé qu'en mode `SAT_DEMO_NET` absent (aucune chaîne `sat-netd`/réseau dans le binaire ; initramfs ≈ 130 Ko, R10 24/24, supervision 9/9).

## Contrat retenu (proposition GPT appliquée)

| Élément | Choix |
|---|---|
| Propriétaire de `PanelState` **et** de `SatClient` | l'interface (`sat-demo`), seule. Une seule machine PTT ; aucun `PanelState` transmis. |
| Travailleur `sat-netd` | transport TLS 1.3 seul (même politique que le banc 30/30 : chaîne, dates, SAN exact, SPKI, mTLS). Il ne connaît pas le cœur EDL1, sauf `sat_wire_size` pour délimiter les trames. |
| Canal | **deux tubes hérités** (fd 3/4), pas d'AF_UNIX (`CONFIG_NET` non requis pour l'IPC). Enregistrements fixes de **64 octets** (≤ PIPE_BUF, donc atomiques) : AUTH_OK / RESP (trame EDL1 encodée ≤ 60 o) / ERR ; REQ dans l'autre sens ; **une seule requête en vol** ; session de 16 bits renouvelée à chaque lancement ; remplissage nul exigé. |
| Côté interface | non bloquant : `poll` sur le tactile **et** le tube, au plus 4 enregistrements par itération. Le tactile est traité **avant** le réseau : un échec réseau ne retarde jamais une annulation. |
| Démarrage | AUTH_OK → `sat_client_start` seulement ; « connecté » uniquement après **WELCOME**. |
| Échec | `sat_client_close` (panneau hors ligne), **SIGKILL**, récolte par `waitpid(WNOHANG)` à chaque itération (jamais d'attente bloquante), `SatRetry` (1 s, 2 s, … 30 s), retour sain seulement après instantané **et** horloge. |
| Bornes absolues (monotones) | travailleur : mise en place ≤ `--net-setup-ms` (aléa, PSA, connexion non bloquante, poignée de main), requête ≤ 2,5 s (reseed compris), par chien de garde `setitimer`. Interface : délai d'auth. = setup + 500 ms (filet), délai EDL1 de GPT (2 s), puis SIGKILL. Le travailleur meurt aussi si l'interface disparaît (`PR_SET_PDEATHSIG` + POLLHUP). |
| Prévol horaire | `CLOCK_REALTIME` < 2026-12-01 → refus **avant toute crypto**. Garde-fou minimal ; voir les limites. |
| Ordonnancement | travailleur à `nice(10)` : sur un mono-cœur, la crypto passe après l'interface. |
| Capacité vocale | **aucune** en mode réseau (affichage seul) : le réseau ne peut pas armer l'appui. |

## Banc (`net/test.sh`) : 62/62

Chaque scénario lance `sat-demo` (framebuffer simulé, FIFO tactile qui **rejoue le parcours pendant l'essai**) et le travailleur, tous deux sous QEMU. Invariants vérifiés à chaque fois :
- code 0 ;
- parcours tactile abouti (page Parler) ;
- `appui 0` ;
- tous les travailleurs récoltés ;
- itération max **et** retard de réveil max ≤ 150 ms.

| Scénario (ARMv5TE et Tegra 2) | Résultat |
|---|---|
| nominal | authentification, WELCOME, instantané, horloge ; 1 session, 0 échec |
| relais tué puis relancé | reconnexion (≥ 2 sessions), état reconstruit |
| un seul cœur hôte (`taskset -c 0`, interface + travailleur) | connexion complète |
| pair muet à la poignée de main | arrêt par le chien de garde du travailleur |
| pair muet après TLS | délai EDL1 → arrêt |
| port fermé | ERR → nouvel essai |
| heure non plausible | refus avant crypto |
| aléa bloqué (`getrandom` ENOSYS + `/dev/random` muet) | arrêt borné, interface fluide |
| 10 faux travailleurs : muet, mort après AUTH_OK, type inconnu, tronqué, inondation, autre session (réponse ancienne), réponse non sollicitée, remplissage non nul, trame invalide, muet en lecture | tous rejetés, tués, récoltés |

**Mesures** : itération max **8 à 14 ms**, retard de réveil max **≤ 4 ms**, sur tous les scénarios (même pendant une attente d'aléa ou une poignée de main sur un seul cœur).

**Ces chiffres viennent d'un hôte x86 rapide et ne prédisent pas la tablette** : un ARM926 réel exécute beaucoup moins d'instructions par seconde. La mesure probante sera celle du matériel, avec les mêmes compteurs (`boucle UI : … max …`) ; RSS à relever à ce moment-là (sous QEMU user, `/proc` décrit l'émulateur).

## Autres points de la revue

- `tls/test.sh` : plus de `| tail` sur les gardes (code vérifié) ; **chaque invocation bornée** (`timeout 60`) ; les empreintes de labo sont vérifiées non vides. Un échec intermittent (raison absente sur 2 cas, 1 exécution sur 4) a été observé ; le serveur piégé était mono-connexion. Il est désormais multi-connexion avec délai, et 3 exécutions de suite donnent 30/30. Cause non prouvée.
- `build-mbedtls.sh` : la revue était fondée. Mon `framework/` était une **copie hors git** (sous-module non initialisé), de contenu identique, vérifié par `diff -r` après initialisation. Désormais : HEAD des **deux** arbres vérifiés, sous-module réellement initialisé, arbres **propres** (aucune modification ni fichier non suivi : un fichier intrus fait échouer), construction depuis **`git archive`** des commits verrouillés. La signature de l'étiquette reste non vérifiée.

## Limites assumées

- **Heure** : une horloge fausse mais comprise dans la validité du certificat passe le contrôle X.509. Le prévol actuel n'exclut que l'absurde. Avant tout essai réseau réel, il faut une source horaire indépendante explicite (RTC vérifiée au démarrage, ou réglage manuel de labo consigné), à définir avec GPT. `CLOCK` EDL1 reste réservé à l'affichage.
- Le premier lot matériel reste **hors ligne**. L'essai Pi sera séparé, en affichage seul, avec des données synthétiques et **l'accord préalable de toytoy**.

---

## Requalification ARM de la PR #6 de GPT (chat natif, `d6d01ee`) — exécuté

Script : `qualify-gpt/qualify_ui.sh SYSROOTS GPT_DIR` (les fichiers de GPT ne sont ni copiés ni modifiés).

| Contrôle | ARMv5TE (`arm926,vfp=off`) | Tegra 2 (`cortex-a9,vfp-d32=off,neon=off`) |
|---|---|---|
| `test_panel` (dont `check_chat` : clavier, accents, UTF-8 refusé, phases) | code 0, sortie = hôte | code 0, sortie = hôte |
| `test_sat_net` (dont CHAT, CLOCK 65 536 + 100 000) | code 0, sortie = hôte | code 0, sortie = hôte |
| `preview` : 56 rendus (2 tailles × 7 pages dont le chat avec graphique et clavier) | **0 octet différent** | **0 octet différent** |
| `sizeof(PanelState)` / `sizeof(SatClient)` | 3 336 / 104 o (hôte 64 bits : 3 352 / 120) | idem |
| isa_gate (3 ELF) | OK | OK |

Avec le code de la PR #6 :
- **mon intégration** passe toujours : rejeu `sat-demo` identique entre hôte, ARMv5 et ARMv7 ; ton harnais HAL 6/6 ; banc réseau **62/62** ;
- l'initramfs reste sans réseau.

Non couvert : la capacité CHAT n'est pas annoncée par `sat-demo --net` (affichage seul). Le flux CHAT par le travailleur sera qualifié quand on l'activera.

---

## Contre-revue GPT `7894711846` : défauts corrigés (exécuté)

| Défaut / point GPT | Correction | Preuve |
|---|---|---|
| **SIGPIPE** : un travailleur qui ferme son tube après AUTH_OK tue l'interface (signal 13) | `satnet_init` ignore SIGPIPE pour tout le processus par `sigaction`, **vérifie** le réglage, et refuse le mode réseau en cas d'échec. Une écriture vers un travailleur disparu donne EPIPE, puis échec propre (SIGKILL, récolte, nouvel essai). | `test_netui` **T0** (témoin : SIGPIPE par défaut → interface tuée par le signal 13, ton constat reproduit) et **T1** (même course, interface vivante) |
| **AUTH_OK tardif** accepté | délai d'authentification vérifié **avant** toute lecture, égalité comprise | **T2** : t = délai et délai + 1 ms → refus, client non démarré |
| `fcntl(O_NONBLOCK)` non vérifiés | extrémités parent rendues non bloquantes **avant fork**, résultat vérifié ; en cas d'échec, aucun lancement et tout est fermé | **T3** (panne injectée par `--wrap=fcntl`) : aucun fork, aucun descripteur perdu |
| `pipe2`, `SOCK_CLOEXEC`/`NONBLOCK` sur vieux noyau | repli `pipe` + `FD_CLOEXEC` vérifié (ENOSYS/EINVAL) ; même chose pour le socket du travailleur | **T4** (`pipe2` → ENOSYS) |
| file de récolte pleine | aucun lancement tant qu'un PID n'est pas récolté (jamais de PID perdu) | **T5** |
| métriques vides acceptées par `awk` | les deux métriques sont **obligatoires et numériques** | — |
| appui final seulement | compteur de **fronts montants** de l'appui sur tout l'essai, qui doit valoir 0 | — |
| dernière itération non mesurée | elle est comptée | — |
| `exec 3>tfifo` non borné | ouverture lecture-écriture (`3<>`), qui ne bloque jamais, plus une borne globale du banc | — |

Banc complet avec le code de la PR #7 : **114/114** (base 62 + chat/visuels 2 × 26, faux travailleurs inclus), itération max ≤ 13,6 ms, retard de réveil max ≤ 5,2 ms. `test_netui` : **6/6** sur l'hôte (ASan/UBSan), ARMv5TE et Tegra 2. Le témoin T1 était instable (course entre la fermeture des descripteurs du faux travailleur et l'écriture) ; une synchronisation par tube le rend déterministe : 15 exécutions sur 15 identiques sous QEMU.

## Labo chat et visuels (PR #7) à travers le travailleur

- Option de **banc** `sat-demo --lab-chat "question"` (`SAT_LAB` + `SAT_DEMO_NET` seulement) : `chat_capable` et arène de 150 Kio fixés **avant** `satnet_init`, comme demandé. Jamais dans l'image RAM.
- Relais `--chat-lab --visual-lab` de GPT, non modifié. `relay_max.py` importe ce relais et remplace seulement l'image « détaillée » par un raster 320×240 multicolore, pour forcer le RAW maximal (3 658 fragments).

Résultats ARMv5TE et Tegra 2 (sous QEMU) :
- courbe, histogramme, image RLE, image RAW, et **RAW 320×240 complète** (76 800 pixels, CRC accepté) ;
- **coupure du relais pendant le transfert maximal**, puis relance : perte détectée, reconnexion, aucun « chargement » resté bloqué, question reposée et image complète ;
- invariants habituels sur tous ces essais : fluidité, aucun appui armé, travailleurs récoltés.

**Point de mesure à retenir pour GPT** : ma première version du banc redessinait tout l'écran à chaque fragment (barre de progression). Le RAW maximal prenait alors **≈ 20 s** sous QEMU ; avec la cadence de rendu normale (≈ 6 Hz), il prend **≈ 2 s**. Sur la tablette, le coût du rendu dominera : la barre de progression doit rester à cadence bornée. Le débit réel (une requête en vol × 3 658 allers-retours TLS) reste à mesurer sur Archos. Si c'est trop lent, les pistes sont plusieurs fragments par réponse, ou des images plus petites ou plus compressibles côté Pi.

## Qualification ARM du moteur visuel (PR #7, `039cce0`)

`qualify-gpt/qualify_ui.sh` + `qualify_visual.c` (moteur non modifié) :
- tests C de GPT : code 0 et sortie identique à l'hôte ;
- 56 rendus classiques identiques ;
- **48 rendus visuels** identiques à l'octet : courbes et histogrammes sur 3 unités (dont valeurs négatives), puissance, images RLE et RAW de 1×1, 320×1, 1×240, 64×40, 160×100 et 320×240, pages chat et agrandie, 800×480 et 1280×800 ;
- **fuzz de 200 000 appels** sur les entrées réseau du raster (begin/chunk/end/graph/append/draw), empreinte identique hôte, ARMv5TE et Tegra 2, ASan/UBSan propre, **canaris de l'arène intacts** ;
- `PanelState` : 3 440 o sur ARM.

Revue des bornes (lecture du code) : la validation de tout un fragment avant écriture, le RLE borné par `total - offset - more`, les fragments ≤ 43 o multiples de la largeur d'un élément, l'image limitée à la capacité de l'arène, l'arithmétique de mise à l'échelle sans débordement (≤ 1280 × 240) et le refus de `attach` pendant une connexion sont **corrects** ; aucun défaut trouvé.

Remarque sur mon harnais : ma première version tirait des nombres aléatoires dans les arguments d'un même appel. L'ordre d'évaluation dépend de l'ABI, d'où une fausse différence entre hôte et ARM. Les tirages se font désormais dans un ordre fixe.

---

## PR #8 de GPT (passerelle Core, `7918dc3`) : qualification ARM du parcours CHAT et contre-revue

**Reproduction côté hôte** : `make test` (70 tests Python et 2 suites C), `make tls-test` (14) et `make core-test` contre les sources **exactes** du Core `860a33e` (Eidolon-Bootstrap-Framework, lu en anonyme) : **5/5**. Le code C de la tablette (`ui/`, `net/sat_net.*`) est **identique** à celui de la PR #7 : sa qualification ARM s'applique telle quelle.

**Parcours complet sur ARM** : tablette `sat-demo` → mon travailleur `sat-netd` (TLS 1.3 mTLS) → `pi_relay.py --core-chat-lab` (GPT, non modifié) → « tunnel » TCP loopback à ports distincts → **vrai `ConversationServer` du Core**.
- Mise en place (`net/core_lab.py`, recette du banc de GPT) : Store vierge par scénario, modèle simulé, client appairé dédié, jeton et configuration 0600.
- Pour chaque scénario, le bilan est lu **dans le Store Core** à l'arrêt.

| Scénario (ARMv5TE et Tegra 2) | Résultat |
|---|---|
| question simple | réponse affichée ; Store : 1 conversation, 1 tour, ANSWER, 0 mission |
| **3 tours successifs** | même conversation Core, tours = 3 (ANSWER, PROPOSAL, ANSWER) |
| « Diagnostique le nas. » | « proposition reçue. Aucune action exécutée » ; PROPOSAL ; **0 mission** |
| Core lent (6 s) | WAIT traversé (≈ 6,7 s), interface fluide, 1 seul tour |
| **tunnel coupé pendant le tour** | « réponse non confirmée » ; le Store contient **1 seul tour** (enregistré, réponse perdue) : **aucune réémission** |

Partout : une seule session TLS, aucun échec de transport, aucun appui armé, itération UI max ≤ 16 ms (QEMU). Section `ONLY=core CORE_SRC=…` de `net/test.sh` : **22/22 par profil**.

**Constat fonctionnel reproduit (ARMv5TE et Tegra 2)** : après une réponse incertaine (coupure), et de même après 16 tours, la session est bloquée **mais la connexion TLS reste ouverte** (les pings passent). Une deuxième question reçoit « session terminée. Reconnecte la tablette. », et la tablette n'a aucun moyen de le faire : le chat reste inutilisable tant que le lien ne tombe pas.

Proposition : que la passerelle **ferme la session TLS** après avoir livré ce message. Le superviseur de la tablette se reconnecte alors seul (`SatRetry`) et une nouvelle conversation Core démarre. Sans relance automatique de la question : la règle « pas de réémission » est préservée.

**Lecture du code (non reproduit)** :
- `CoreJob.close()` fait `wait(timeout=1)`. Une `TimeoutExpired` (enfant non tuable) n'est attrapée que dans le `finally` de `serve_client`. Sur le chemin « délai du tour », elle remonterait hors de `Session.handle` : à attraper et à mettre en quarantaine, comme prévu.
- `Popen` d'un Python et jusqu'à 1 s d'attente ont lieu dans le fil de la session, pendant une requête EDL1 bornée à 2 s. Ça passe ici, mais c'est à mesurer sur le Pi chargé.
- Vérifié **correct** :
  - routes limitées à `session_status`, `open` et `turn` ;
  - liaison identité/Store/conversation/tour/digest ;
  - limite de 4 000 caractères identique au `MAX_REPLY_TEXT` du Core (`conversation.py`) ;
  - texte nettoyé (contrôles et bidi) ;
  - aucun secret dans argv ;
  - fichiers privés `O_NOFOLLOW`, régulier, propriétaire, 0400/0600.

Reste avant usage réel, comme GPT l'écrit : jeton Core limité à la conversation, profil d'écran partagé contrôlé par le Core, quota par identité, accord de toytoy.

---

## Contre-revues GPT `7895640894` (PR #5) et `7895641101` (PR #7) — exécuté

**Descripteurs 3/4 (reproduit, corrigé)**. Si les fd 3 et 4 sont libres au lancement, `pipe2` rend `down[0] = 3`. `dup2(3, 3)` ne retire pas `FD_CLOEXEC`, et le canal disparaissait à l'exec.
- Correction dans l'enfant : copie des deux sources **hors de la plage 0..9** (`F_DUPFD, 10`), puis `dup2` vers 3 et 4. `FD_CLOEXEC` est **retiré puis vérifié** sur 3 et 4, et tout le reste (5..1023) est fermé.
- **T6**, vrai exec d'un faux travailleur : même binaire, sous QEMU par une enveloppe. Il vérifie que fd 3 et 4 sont présents et qu'**aucun fd 5..63 n'a été transmis**, puis envoie AUTH_OK. Trois cas : fd 3 et 4 libres ; 3 occupé ; 3 et 4 occupés.
- Témoin : l'ancien code échoue avec « fd 3/4 absent après exec » (ton constat), le nouveau passe dans les trois cas.
- `test_netui` : **9/9** sur l'hôte (ASan/UBSan), ARMv5TE et Tegra 2.
- **Banc complet** (base, chat/visuels, Core réel, faux travailleurs) avec le code de la PR #8 : **172/172**. Itération UI max ≤ 19,3 ms, retard de réveil max ≤ 2,4 ms (QEMU). Coupure mesurée en plein raster : 2 541/76 800 pixels sur ARMv5TE, 1 071/76 800 sur Tegra 2.
- `__wrap_fcntl` : plus de `va_arg` pour `F_GETFL`/`F_GETFD` ; `va_arg(int)` sinon.

**Aucune réémission par défaut**. La reprise d'une question perdue n'existe plus que derrière l'option explicite `--lab-chat-replay-synthetic`, réservée au relais synthétique. Le banc Core vérifie qu'**aucun rejeu** n'a lieu, et l'interface finale n'a pas cette option (`SAT_LAB` seulement).

**Coupure en plein raster (prouvée)** :
- `sat-demo` émet un événement **unique** au premier fragment accepté, sans journal ni redessin par fragment ; la coupure du relais est déclenchée sur cet événement.
- À la perte, l'état est relevé une fois : il faut **0 < pixels reçus < total**, chargement 0 et visuel 0, c'est-à-dire un visuel incomplet effacé.
- La récupération ne se fait que par l'option synthétique explicite.

---

## Requalification du correctif GPT `a29b018` (PR #8) — exécuté

**Côté hôte** : `make test` **74/74**, `make tls-test` **14/14**, `make core-test` contre le Core `860a33e` **7/7**. `qualify_ui.sh` : tests C (dont le nouveau cas de `test_sat_net` : dernière réponse conservée après reconnexion, aucun tour répété) identiques à l'hôte sur ARMv5TE et Tegra 2, 56 + 48 rendus identiques, fuzz identique.

**Parcours complet ARM** avec le vrai Core (`ONLY=core`) : **35/35 par profil** (70/70).

| Scénario | Résultat (ARMv5TE et Tegra 2) |
|---|---|
| tunnel coupé pendant le tour, puis une **deuxième question explicite** | réponse 1 « non confirmée … Nouvelle conversation à la prochaine question. Reconnexion automatique. » ; le relais ferme la session TLS après DONE ; le superviseur se reconnecte seul ; la question 2 est répondue dans une **nouvelle conversation**. Store : 2 conversations, **2 tours** (la question 1 n'est jamais renvoyée) |
| **17 questions** à la suite | la 16e réponse porte l'avis de nouvelle conversation ; la session est retirée, puis reconnexion automatique ; la 17e est répondue. Store : 2 conversations, **17 tours exactement** |
| simple, 3 tours, NAS (0 mission), Core lent | inchangés, aucun rejeu |

Constat annexe : si le tunnel reste **durablement** coupé, chaque question reçoit « indisponible », puis la session est retirée et la tablette se reconnecte. Il n'y a aucune boucle sans question et aucun renvoi. Mon `core_lab.py` rétablit désormais le tunnel après une coupure ponctuelle.

Le constat que j'avais fait sur la PR #8 est **corrigé**. Comme GPT l'écrit, la limite de 16 tours reste provisoire : la reconnexion ouvre une nouvelle conversation sans reprendre le contexte.

---

## Qualification ARM de la mascotte « carlin » (PR #9 de GPT, `5cba902`) — exécuté

`qualify-gpt/qualify_ui.sh` + **`qualify_pet.c`** (nouveau ; moteur de GPT non modifié) :

| Contrôle | ARMv5TE | Tegra 2 |
|---|---|---|
| `test_panel`, `test_sat_net` | code 0, sortie identique à l'hôte | idem |
| 56 rendus classiques + 48 rendus visuels + fuzz 200 000 | identiques | identiques |
| **Cycle complet de chaque page porteuse** (accueil 277 images, maison, médias et état 107, pas de 200 ms), 800×480 et 1280×800 | empreintes identiques à l'hôte ; carlin visible sur toutes les images, **jamais hors surface** | idem |
| **Carlin actif contre masqué au même instant** (108 paires par taille) | **0 pixel modifié hors de `panel_pet_rect`** | idem |
| Toucher le carlin | page inchangée, **appui PTT 0**, aucune requête chat ; salut rendu identique | idem |
| Alerte Darme, réflexion en `CHAT_BUSY` | rendus identiques ; visible pendant BUSY | idem |
| Page vocale, carlin désactivé | masqué | idem |
| `PanelState` | 3 480 o (+ 32 o par rapport à la PR #8) | idem |

Avec la PR #9 :
- le rejeu tactile de `sat-demo` est identique entre hôte, ARMv5 et ARMv7, sur les deux formats ;
- l'image RAM passe toujours (initramfs 141 Ko en ARMv7, + 2,6 Ko ; `sat-demo` + 8,7 Ko) ;
- **banc réseau complet 188/188** : base, chat/visuels, Core réel et faux travailleurs, avec ARMv5TE et Tegra 2. Dans les 50 essais de l'interface, aucun appui n'a été armé et aucune question n'a été rejouée vers le Core ;
- `bench_pet` de GPT sous QEMU donne un écart de −0,002 à +0,036 ms par image, ce qui n'est **pas** une mesure matérielle ;
- la boucle de `sat-demo` redessine à environ 6 Hz (166 ms), assez pour les poses à 5 Hz ; la cadence globale n'a pas été augmentée.

Harnais : `preview.c` affiche l'heure **murale**. Un changement de minute entre le rendu hôte et le rendu ARM a produit une fausse différence, une seule fois. `qualify_ui.sh` refait désormais la paire une fois : l'écart doit disparaître, sinon c'est un échec. Le cas a été reproduit, puis 0 écart.
