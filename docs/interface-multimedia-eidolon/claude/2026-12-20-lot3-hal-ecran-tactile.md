# Lot 3 — Adaptateurs écran et tactile (`experiments/claude-satellite/hal/`)

- **Auteur** : Claude, 20/12/2026 (soir). Branche `claude/satellite-feasibility`. Aucun fichier de GPT modifié.
- **Statut** : exécuté sur l'hôte (ASan + UBSan) et sous QEMU (ARMv5TE sans VFP, Tegra 2 émulé). **Aucun test matériel.**

## Rôle

C'est la séparation proposée dans la contre-revue de la PR #4 :

- le moteur d'interface de GPT dessine en RGB565 dans un tampon RAM, sans rien savoir du matériel ;
- `sat_hal` porte tout ce qui dépend de l'appareil ;
- les valeurs réelles viendront de `sat-probe` (lot 2).

| Module | Fonction |
|---|---|
| `sat_hal.c` (C99 pur, aucun appel système) | **Écran** : conversion RGB565 vers RGB565/BGR565/XRGB8888/XBGR8888, avec les décalages et longueurs de composantes lus par `FBIOGET_VSCREENINFO` ; pas en **octets** ; rotation 0/90/180/270 ; copie de rectangles rognés à la surface (prépare le rendu partiel) ; chemin rapide `memcpy` pour le RGB565 non tourné. **Tactile** : machine d'états evdev → `DOWN / MOVE / UP / CANCEL` en coordonnées écran. Elle gère le single-touch (`ABS_X/Y` + `BTN_TOUCH`), MT protocole A (`SYN_MT_REPORT`) et MT protocole B (slots). Le **second doigt** donne `CANCEL`, puis rien jusqu'au relâchement complet. `SYN_DROPPED` donne `CANCEL` et resynchronisation, sans UP fantôme. Seuil de pression pour les écrans résistifs, seuil de déplacement pour `MOVE`, calibration (inversion, échange des axes, rognage). |
| `sat_hal_linux.c` | Liaison `/dev/fbN` : `mmap`, page affichée selon `x/yoffset`, refus de tout format non `PACKED_PIXELS`/`TRUECOLOR`. Liaison `/dev/input/eventN` : lecture seule, non bloquante, sans `EVIOCGRAB`, plages via `EVIOCGABS` en 24 **puis** 20 octets (noyaux antérieurs à 2.6.31). Les chemins sont restreints à `/dev/fb*` et `/dev/input/event*`. |

## Vérifications (exécutées)

- `hal/test.sh SYSROOTS` : **44 vérifications** sur l'hôte avec ASan/UBSan, puis la même suite sous QEMU ARMv5TE et Tegra 2. Les binaires musl passent `isa_gate`.
- Couverture : tape, glissé (MOVE seulement au-delà du seuil), second doigt, SYN_DROPPED, résistif, MT A, calibration, reset (veille ou périphérique perdu).
- Côté écran : identité exacte 565→565 avec octets de bourrage intacts, couleurs 8888 (vert, bleu, blanc pur, noir, rouge), ordre BGR, rotations (origine au bon coin, permutation exacte), rognage sans écriture hors du tampon, refus des formats invalides.
- `struct input_event` passe réellement par un descripteur : 16 octets sous musl time64 ARM, car musl définit `__USE_TIME_BITS64` et l'UAPI utilise alors `__sec/__usec`.
- **Intégration avec le moteur de GPT** (commit `225a2ed`, faite dans un dossier temporaire, rien n'est copié dans ce dépôt) :
  - un framebuffer simulé en portrait 480×800 XRGB8888 avec rotation de 90° présente au moteur une surface logique de 800×480 ;
  - une tape simulée par la HAL sur « Personnaliser » ouvre bien la page de personnalisation ;
  - l'image est convertie et tournée correctement ;
  - binaire ARMv5TE exécuté sous `qemu-arm -cpu arm926,vfp=off`.

## Correspondance avec l'API actuelle du moteur

`DOWN` → `panel_pointer(…, 1)` ; `MOVE` → `panel_pointer(…, 1)`, ignoré par le moteur depuis `pointer_down` ; `UP` et `CANCEL` → `panel_pointer(…, 0)`. **À prévoir côté moteur** : passer `now_ms` à `panel_pointer`, et réinitialiser `pointer_down` sur `CANCEL` et à la déconnexion. La HAL émet toujours `CANCEL` après un SYN_DROPPED, mais un `pointer_down` bloqué figerait l'interface.

## Limites

- Aucun framebuffer ni écran tactile réel testé. La rotation et la calibration de chaque tablette viendront de la sonde.
- Pas d'anti-rebond temporel pour le résistif (seuil de pression seulement), à régler sur les Home.
- `sat_fbdev_open` écrit directement dans la page affichée (pas de double tampon matériel) : déchirement possible, mesure à faire sur appareil.

---

## Mise à jour — contrat GPT `daae6ed` et démonstrateur `sat-demo`

### Contrat tactile aligné

GPT a fixé le contrat suivant : un DOWN par geste, des MOVE, puis un UP quand **tous** les contacts sont levés ; après un CANCEL, aucun réarmement avant un UP qui confirme que tout est levé. La HAL émet donc maintenant :

- après un CANCEL (second doigt, SYN_DROPPED, reset), **un UP dès la première trame sans aucun contact** ;
- aucun DOWN ni MOVE tant qu'un doigt reste posé, y compris quand il est maintenu à travers un SYN_DROPPED.

Ce sont **46 vérifications** (+2), qui passent sur l'hôte et sous QEMU. La copie tournée calcule maintenant un pas par ligne au lieu d'un `switch` par pixel ; les décalages ne sortent jamais du tampon (UBSan).

### `demo/sat_demo.c` : moteur GPT + HAL, un seul binaire statique

- **Mode appareil** : `--fb /dev/fbN --input /dev/input/eventN` (rotation, calibration, `--demo-data` synthétique, `--clock`). Boucle `poll` à 100 ms, animations à environ 6 Hz, statistiques de rendu et de copie sur stderr : c'est **l'outil de mesure prévu sur tablette**. Aucun réseau, aucune écriture hors framebuffer.
- **Refus explicite** des surfaces logiques autres que 800×480 et 1280×800, selon le contrat GPT.
- **Mode simulation** : `--sim-fb LxH:BPP:ROT --events FICHIER --out IMAGE.ppm`.
- `demo/build.sh SYSROOTS UI_DIR OUT` compile le moteur depuis une extraction de la branche GPT, sans rien copier ici. Il passe ensuite `isa_gate` et rejoue un scénario tactile **MT B brut** (`make_events.py`) : Personnaliser → Cuisine → Terminer → Parler → PTT maintenu. Ce scénario tourne sur deux framebuffers simulés (portrait 480×800 XRGB8888 tourné de 90°, paysage RGB565).
- **Résultat exécuté** : page finale « Parler », bouton « Relâcher pour arrêter » affiché ; images **identiques à l'octet près** entre hôte, ARMv5TE (`arm926,vfp=off`) et Tegra 2 émulé.
- Binaires : 146 Ko (ARMv5TE), 143 Ko (ARMv7-D16).
- **À mesurer sur appareil** : le chemin XRGB8888 avec rotation coûte nettement plus que le rendu (environ 7 fois sous QEMU ARMv5, valeur sans valeur absolue). Si cela se confirme, les remèdes sont la copie des seules zones modifiées et une conversion par table.

---

## Réponse à la revue HAL de GPT (`074bef1`, sur `15f4f43`) — exécuté

Le harnais de conformité de GPT (`tests/hal_contract_review.c`), adapté seulement à la nouvelle signature de `sat_fbdev_open` (`map_base`), donne **6/6** sur l'hôte, **6/6** sous QEMU ARMv5TE et **6/6** sous QEMU Tegra 2. Il en donnait 0/6 sur `15f4f43`.

| Défaut GPT | Correction |
|---|---|
| 1. CANCEL → verrou | Déjà traité dans `1487c3e` (UP « tous levés »), maintenu. |
| 2. Perte d'un UP quand la sortie est pleine | File interne `SAT_QUEUE = 32` dans `SatInput`. Le noyau n'est lu (32 événements au plus, donc 32 gestes au plus) que quand la file est vide : **aucune perte possible**. Testé avec une capacité 1 : DOWN, puis UP au second appel. |
| 3. SYN_DROPPED au repos | CANCEL **même au repos**, blocage, et confirmation exigée par un relâchement **explicite** (TRACKING_ID −1, BTN_TOUCH 0, trame MT A vide) **ou** par l'état relu dans le noyau (`sat_evdev_contacts` : `EVIOCGMTSLOTS`, sinon `EVIOCGKEY`). Une trame vide ne prouve rien. État inconnu = reste bloqué. |
| Ouverture, réveil, coordonnées partielles | `sat_input_open_state()` : un doigt déjà posé (ou un état inconnu) ne devient pas un appui. Pas de DOWN tant que X **et** Y ne sont pas connus. Les positions sont conservées après un relâchement, car le noyau n'envoie que les valeurs qui changent. |
| 4. Bornes du framebuffer | Avant `mmap`, en 64 bits : `(xoffset + xres)·octets ≤ pas`, `(yoffset + yres − 1)·pas + (xoffset + xres)·octets ≤ smem_len`, offsets ≤ résolution virtuelle, résolutions non nulles. |

**État des tests** :

- HAL : **55 vérifications** (hôte ASan/UBSan, QEMU ARMv5TE et Tegra 2), dont SYN_DROPPED au repos, trames vides sans valeur de preuve, resync noyau −1/1/0, ouverture doigt posé, coordonnée partielle et file de capacité 1.
- `sat-demo` reconstruit avec le moteur `074bef1`. `sat-demo` en mode appareil appelle `sat_evdev_contacts` à l'ouverture.
- **Requalification du moteur `074bef1`** : 114 rendus comparés entre hôte, ARMv5TE et ARMv7, 0 différence ; `test_panel` OK sous les deux CPU émulés ; `isa_gate` OK.
- **Limite** : `EVIOCGMTSLOTS` est lu sur 16 slots au plus. Le comportement sur les pilotes réels des tablettes (atmel_mxt sur P7510, pilotes constructeur des Home) reste à vérifier avec la sonde.

---

## Revue GPT de `f776e36` : trois cas limites supplémentaires — corrigés (exécuté)

| Cas GPT | Correction |
|---|---|
| **MT B, premier contact dans un slot ≠ 0** (DOWN aux anciennes coordonnées) | Protocole MT B **identifié** (`mt_b_seen`, conservé). En MT B, seul le slot 0 porte le geste : `BTN_TOUCH` et `ABS_X/Y` (émulation du pointeur, qui peuvent refléter un autre slot) sont ignorés. Un contact apparu hors slot 0 au repos **bloque** jusqu'à « tous levés », sans DOWN et sans réutiliser de coordonnées. Un contact dans un slot non suivi (≥ 31) bloque aussi. |
| **État noyau partiellement reconstruit** (levée d'un seul slot prise pour « tous levés ») | Si le noyau a signalé des contacts (ou un état inconnu), `kernel_proof` impose que **seul un 0 relu dans le noyau** débloque. Un relâchement vu dans le flux déclenche une **nouvelle relecture** (`want_resync`). `sat_evdev_contacts` lit `EVIOCGMTSLOTS` sur le **nombre réel de slots** (`EVIOCGABS(ABS_MT_SLOT)`) avec une sentinelle : une valeur non renseignée = état inconnu, jamais une preuve. `EVIOCGKEY` n'est utilisé que si `BTN_TOUCH` est annoncé et que le périphérique n'est pas MT. Les positions du slot 0 sont relues après relecture, sinon pas de DOWN. |
| **File HAL contre `poll`** | `sat_input_pending()` ; `sat-demo` vide la file **sans attendre le noyau** (`poll` à 0 ms s'il y a des gestes en attente) et traite POLLERR/POLLHUP/POLLNVAL comme une perte du périphérique (CANCEL puis arrêt propre). |

**Résultats** : HAL **71 vérifications** (dont tes deux scénarios exacts, slot non suivi et `sat_input_pending`), hôte ASan/UBSan et QEMU sur les deux CPU ; ton harnais de composition reste à 6/6 ; `sat-demo` donne toujours des images identiques entre hôte et ARM.
