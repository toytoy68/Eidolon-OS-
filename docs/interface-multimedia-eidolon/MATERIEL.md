# Matériel et sélection des cibles

## Inventaire de départ (observations utilisateur, 20/12/2026)

| ID de labo | Appareil | Situation | Usage autorisé |
|---|---|---|---|
| A7HT-REF | Archos 7 Home Tablet n°1, révision inconnue | Fonctionnelle | Référence conservée intacte ; ne pas démonter, reflasher ou modifier. |
| A7HT-FAULT | Archos 7 Home Tablet n°2, révision inconnue | Affichage intermittent et musique pendant démontage ; tactile non fonctionnel à ce moment. Après rebranchement des nappes, écran noir. | Diagnostic de réparation séparé du logiciel ; nappe LCD suspectée fissurée à sa base (non confirmé). Ne pas flasher pour traiter ce symptôme. |
| CAND-G8-01 | Annonce Archos « 7o », 8 Go, 5 €, déclarée fonctionnelle/état neuf | Non acquise ; confirmer référence exacte, démarrage et audio. | Candidate privilégiée si véritable Archos 70 Internet Tablet Gen8. |
| CAND-A7HB-01 | Annonce à 5 €, photo arrière marquée A70HB et FCC SOV7700 | Non acquise ; FCC identifie une 7 Home Tablet. | Candidate Display, pas Gen8. |
| CAND-A7HT-02 | Offre 3 € envisagée pour Home 7 proposée à 5 € sans chargeur | Non acquise, identité à confirmer (peut être la même annonce). | Candidate pièces/portage si état et alimentation compatibles. |
| CAND-P7510 | Samsung Galaxy Tab 10.1 Wi-Fi, GT-P7510 | Annonce locale (prix non communiqué), photo du système Android 4.0.4, kernel 3.1.10 et build IMM76D.XXLPH ; non acquise. | Candidate prioritaire pour prototype Linux : port p4wifi existant à étudier, fonctionnement réel à confirmer. |
| CAND-P5110 | Samsung Galaxy Tab 2 10.1 Wi-Fi, GT-P5110 | Acquisition décidée le 26/12/2026, lot à 6 € avec Archos 70b Xenon HS ; réception à confirmer. CyanogenMod 11/Android 4.4.4 visibles sur annonce. | P0 documentaire pour Linux maintenable (espresso10) ; [fiche et qualification](GT-P5110.md). Aucun test réel ni flash autorisé. |
| CAND-OTHER | 2–3 autres modèles à petit prix recherchés | Aucun modèle confirmé | Ajouter après identification ; éviter de multiplier les portages avant un premier prototype. |

Pas de photos de vendeurs, données personnelles, numéros de série, adresses réseau réelles ni informations de compte dans le dépôt public.

## Familles à ne pas confondre

Les spécifications suivantes sont des repères historiques, **pas** des mesures sur nos exemplaires.

| Famille | CPU / ISA probable | RAM rapportée | Interface | Périphériques et stockage | Boot |
|---|---|---|---|---|---|
| 7 Home Tablet V1 (A70HB associé à SOV7700) | Rockchip RK2808, ARM9/ARMv5TE probable, fréquences variables | 128 Mo rapportés | LCD 7”, 800×480, tactile résistif | Haut-parleurs, casque, USB, microSD, Wi-Fi ; micro/caméra non documentés dans le manuel, vérifier avant de promettre le vocal. | Android 1.5 historique ; méthode Rockchip/recovery propre à la révision à étudier, pas SDE Gen8. |
| 7 Home Tablet V2 | RK2818, ARM9/ARMv5TE probable | 256 Mo souvent rapportés, sources divergentes | 7”, 800×480, résistif | Inventorier audio, tactile, NAND et Wi-Fi sur appareil. | Android 2.1 rapporté ; firmware et partitionnement à distinguer de V1. |
| 70 Internet Tablet Gen8 8 Go (A70S à confirmer) | TI OMAP3630 rapporté, Cortex-A8 1 GHz, ARMv7-A, SGX530 | 256 Mo selon plusieurs fiches historiques ; wiki Qt Gen8 indique 512 Mo partagés : mesurer RAM physique/accessible ; dimensionner pour 256 Mo en attendant. | LCD 7”, 800×480, capacitif multitouch | 8 Go flash, microSD, Wi-Fi n, Bluetooth 2.1, haut-parleur, microphone intégré, webcam frontale VGA, USB, mini-HDMI, prise casque ; capacités logicielles à valider indépendamment. | Android 2.x ; piste officielle historique Special Developer Edition (SDE), BSP OpenEmbedded/Ångström ; vérifier le modèle, provenance, accès et récupération. |
| Samsung Galaxy Tab 10.1 Wi-Fi GT-P7510 (p4wifi) | NVIDIA Tegra 2 T20, Cortex-A9 double cœur 1 GHz, ARMv7-A **sans NEON** (vérifier ABI et compilation). | 1 Go | 10,1” PLS, 1280×800 capacitif (fiche pmaports indique 1280×720 : mesurer l'affichage réel). | Stockage interne 16/32 Go selon version (capacité de l'annonce inconnue), pas de microSD, Wi-Fi a/b/g/n, haut-parleurs/casque, micro et caméras avant/arrière à qualifier ; connecteur Samsung propriétaire. | Android 4.0.4/kernel 3.1.10 visibles sur l'annonce ; LineageOS/CyanogenMod p4wifi et port postmarketOS testing (linux-postmarketos-grate), Heimdall documenté dans deviceinfo. Vérifier révision, recovery et état du port. |
| Samsung Galaxy Tab 2 10.1 Wi-Fi GT-P5110 (espresso10) | TI OMAP4430, Cortex-A9 double cœur 1 GHz, ARMv7-A avec NEON attendu | 1 Go | 10,1”, 1280×800 capacitif | 16/32 Go selon version, microSD, Wi-Fi, Bluetooth, audio/micro à qualifier ; connecteur Samsung 30 broches. | CyanogenMod 11 visible ; DTS Linux amont espresso10 et paquet Nura ARMv7 existants. Chemin de boot et retour à confirmer. |
| Autres tablettes | Inconnu | Inconnu | Inconnu | Identifier SoC, connectivité, micro, caméra, écran, chargeur | Cibles futures, pas de support annoncé. |

La photo A70HB/FCC SOV7700 correspond à la famille Home Tablet (dossier FCC de 2010), et ne permet pas de confirmer la révision PCB ou le fonctionnement. [Sources](SOURCES.md).

## Priorité proposée après découverte de la Samsung

Si le prix et l'état sont acceptables (annonce en retrait sur place), **GT-P7510** pourrait être le premier matériel de développement : plus de RAM, écran plus grand, piste de Linux embarqué déjà documentée (pmaports p4wifi). Le système final restera notre rootfs et UI maison, sans dépendance au bureau postmarketOS ni à Android ; réutiliser seulement les travaux de portage compatibles. Vérifier kernel, DTS, alimentation, Wi-Fi, audio et tactile ainsi que disponibilité des sources et firmware. Vérifier l'absence de NEON avant tout binaire ARMv7 ; tester CPU et ISA. Ne pas considérer le port testing comme entièrement fonctionnel. Le premier portage 7 pouces sera ensuite le test de frugalité.

**Actualisation 26/12/2026 :** la GT-P5110 devient une candidate P0 pour un noyau maintenable, en raison de son DTS dans Linux amont. Voir [étude dédiée](GT-P5110.md) pour sources, limites, comparaison et qualification. La GT-P7510 demeure une cible distincte ; les SM-T560 et GT-N5110 restent en R&D sur la branche Claude. Aucun changement de priorité n'autorise une manipulation matérielle.

## Fiche d'identification à compléter pour chaque exemplaire

- Référence fabricant, variante exacte, FCC ID, révision PCB, référence dalle LCD et contrôleur tactile ; étiquette et photos privées au labo.
- SoC/ISA réelle, ABI, RAM physique/accessible, stockage (NAND, eMMC, partitions), kernel, firmware, bootloader, récupération.
- Écran/rétroéclairage : résolution, format, stride, orientation, modes de veille ; tactile : type, calibration, événements.
- Wi-Fi/chipset/firmware, USB host/device, connectivité possible sans Internet ; réseau de test uniquement.
- Audio ALSA, microphone/casque, haut-parleurs, caméra ; échantillonnage et périphériques accessibles.
- Chargeur : tension, courant nominal, polarité et connecteur selon étiquette/manual ; **ne pas supposer la compatibilité USB ou d'un chargeur trouvé**. Batterie : état/gonflement, température, comportement lors d'une coupure secteur. Ne pas maintenir une batterie douteuse sous charge ; ne pas improviser son retrait ou remplacement sans confirmer le circuit et la sûreté.
- Démarrage, consommation murale écran actif/éteint, température, disponibilité après coupure et recovery.

## Critères d'achat et de priorité

Budget cible 3–5 € hors chargeur/transport, à mesurer en coût total. Demander photo allumée et dos, tactile, chargeur/prise, Wi-Fi, son et état physique de la batterie. Préférer un modèle identifié, écran/tactile valides, RAM ≥256 Mo, chemin de boot/récupération documenté et sources kernel disponibles. Micro intégré et caméra sont des bonus, non bloquants pour mode Display. Un exemplaire sacrifiable avec recovery fiable est plus utile pour le premier portage qu'une collection non identifiée. Aucun achat/démontage de la tablette de référence demandé au développement.
