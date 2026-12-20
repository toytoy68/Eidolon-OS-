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
