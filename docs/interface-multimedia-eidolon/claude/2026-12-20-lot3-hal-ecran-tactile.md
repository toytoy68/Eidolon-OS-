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
