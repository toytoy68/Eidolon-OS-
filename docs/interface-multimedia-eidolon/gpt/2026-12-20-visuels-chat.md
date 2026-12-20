# Chat Eidolon — réponses visuelles natives, lot 1
GPT — 20 décembre 2026. Lot de laboratoire, basé sur la PR chat #6.
Aucun déploiement Pi, accès au Core, téléchargement de firmware ni flash.

## Objectif
Répondre en texte et en visuel sur les Archos et la Samsung, sans navigateur,
GPU, décodeur complexe ou serveur multimédia embarqué. Les captures proviennent
du moteur C après réception de trames TLS de laboratoire, pas de maquettes.

- Encadré à droite de la réponse ; toucher pour agrandir, retour au chat.
- Deux barres énergie existantes conservées ; courbes et histogrammes de
  2 à 12 points, axe vertical numérique, heures de début et fin.
- Unités v1 : watts entiers (0–30000), température en dixièmes de °C
  (-500–800), batterie en pourcentage (0–100).
- Image RGB565, 1×1 à 320×240, ratio préservé sur 800×480 et 1280×800.
  Redimensionnement par plus proche voisin (choix léger, pixels visibles
  en grand). Pas d'animation, de vidéo, de galerie ni de téléchargement URL.
- Une réponse = un seul visuel ; pas de texte serveur interprété en HTML.
  Les données sont fictives et le texte du labo le signale.

## Contrat EDL1
Bit optionnel 8 (`SAT_CAP_VISUAL`) en plus de CHAT. Négocié seulement si le
client a fourni une arène d'image et le relais a activé le labo visuel.
Les anciens pairs conservent les fonctionnalités précédentes. Pas de nouvelle
taille de trame, pas de serveur push, une demande en vol.

Tags du payload CHAT_CHUNK (entiers multioctets big endian) :

| Tag | Payload | Validation |
|---|---|---|
| 4 | style:u8, unité:u8, n:u8, début:u8, pas:u8, n×i16 | style 1 courbe / 2 barres, unité 1 W / 2 °C×10 / 3 %, 2–12 points, pas horaire positif, fin ≤23 h |
| 5 | largeur:u16, hauteur:u16, encodage:u8, CRC32:u32 | encodage 1 brut RGB565 BE, 2 RLE (compte 1–255, pixel BE) |
| 6 | offset pixels:u32, données ≤42 octets | offset exactement égal au nombre déjà reçu ; triplets RLE ou paires brutes complets ; débordement interdit |
| 7 | aucun autre octet | nombre de pixels exact et CRC32 IEEE du raster BE décompressé |

L'image n'est pas affichable avant le tag 7 validé. Tout fragment est d'abord
validé en entier ; une coupure, erreur, annulation, trame hors ordre ou DONE
prématuré efface l'état en cours. CRC32 sert uniquement à contrôler
l'intégrité d'assemblage ; l'authentification est celle de TLS. Aucune
commande de capture audio/caméra ou d'actionneur n'est ajoutée.

Le client demande les fragments image sans attendre les 250 ms du polling
texte/WAIT, tout en laissant la priorité aux horloges et snapshots.
Le délai par demande reste 2 s et le délai total de réponse 120 s.
Un raster bruité 320×240 peut nécessiter 3658 fragments de pixels, plus
BEGIN/END ; ce format conservateur à petites trames peut donc être trop
lent sur le vrai Wi-Fi. Prévoir des miniatures en priorité, qualifier
le débit/latence, puis envisager un canal image par blocs plus grands
négociés explicitement. Pas de promesse de débit en matériel réel.

## Intégration
`panel_visual_attach()` reçoit une arène uint16_t alignée, exclusive et
persistante avant l'initialisation réseau. Réserver `PANEL_IMAGE_PIXELS`
= 76800 pixels, 153600 octets soit 150 KiB maximum. Sans arène, aucun
coût de tampon image et aucune capacité visuelle étendue annoncée.
Le moteur ne possède ni allocation dynamique d'image, ni décodeur PNG/JPEG.
L'intégrateur doit transférer les événements validés du worker réseau
vers le propriétaire du PanelState ; ne jamais muter l'arène pendant son
rendu depuis un autre thread/processus. Premières images RAM hors réseau
inchangées. Temps de rendu, mémoire totale et non-blocage de l'UI réels
à mesurer avec Claude.

`relay/visual_codec.py` convertit éventuellement un fichier local
PNG/JPEG explicitement choisi côté serveur : Pillow facultatif, source
≤8 Mio et ≤16 M pixels, mono-image, EXIF, réduction, alpha sur fond sombre,
RGB565, choix RLE seulement si moins de trames. Le protocole ne permet
pas de demander un chemin arbitraire ni une URL. En labo, uniquement
les illustrations synthétiques produites en mémoire ; intégrer les
images générées localement par le Core dans un lot distinct.

## Qualification hôte
- `make test` : deux suites C et 58 tests Python (dont codec brut/RLE,
  taille maximale, PNG/JPEG local, graphes, opt-in et compatibilité).
- `make tls-test` : 14 scénarios TLS 1.3 mutuel, dont courbe, histogramme,
  raster brut et illustration RLE ; transport loopback, clés temporaires.
- Suites C ASan/UBSan : passées (détection de fuites désactivée car LSan
  non supporté dans cet environnement).
- Tests de garde du framebuffer et de l'arène, rendu exact de quadrants
  RGB, offsets, dimensions, CRC, trames incomplètes, ouverture/retour.
- Exemple maison 160×100 : 16000 pixels reconstruits, CRC32 5762e5eb.
  33 trames d'image (BEGIN et END inclus), ~3,3 s pour l'échange complet
  sur le PC ; ne représente pas un débit Archos.
- Captures : dossier `experiments/gpt-satellite/previews/visuel-*.png`.

ARMv5 soft-float et ARMv7 sans NEON : à requalifier avec la toolchain
Claude (pas disponible ici), contrôle ISA, QEMU, comparaison PPM,
mesure de mémoire et comportement du worker réseau lors d'un transfert
long. Aucun test physique ni connexion au vrai Pi.
