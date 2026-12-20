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
