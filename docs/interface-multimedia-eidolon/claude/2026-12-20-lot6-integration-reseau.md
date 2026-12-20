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
