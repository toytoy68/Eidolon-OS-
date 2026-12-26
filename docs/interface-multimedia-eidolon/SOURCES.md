# Sources et vérifications à reprendre

Consultation documentaire initiale : 20 décembre 2026. Les pages historiques et fiches marchandes ne garantissent pas la disponibilité actuelle des images ni la correspondance avec une révision donnée. Vérifier les fichiers, licences, signatures éventuelles et empreintes avant tout usage.

| Source | Apport | Limite |
|---|---|---|
| [FCC dossier SOV7700](https://fccid.io/SOV7700) | Dossier d'homologation 2010 identifiant Archos 7 Home Tablet ; photo annonce A70HB/SOV7700. | FCC ID ne donne pas la révision précise ni l'état matériel. |
| [Manuel 7 Home Tablet](https://files.f.ua/statik/files/products/archos/7-home-tablet_7129.pdf) | Description des commandes, écran, alimentation et ports ; aucun microphone/caméra indiqué. | Copie historique ; absence dans le manuel ≠ preuve définitive d'absence. |
| [Comparaison Home V1/V2, forum](https://www.androidtablets.net/threads/archos-7-home-tablet-version-differences.8599/) | RK2808/RK2818 et RAM rapportés. | Contribution communautaire ancienne explicitement incertaine ; vérifier sur matériel. |
| [Manuel 70 Internet Tablet](https://www.notice-facile.com/notice/3060011/archos%2B70-internet-tablet) | Micro intégré, webcam, indications des ports. | Copie du manuel ; vérifier variante exacte. |
| [Fiche 70 Internet Tablet 8 Go](https://www.bhphotovideo.com/c/product/734950-REG/Archos_501582_70_internet_tablet_8GB.html) | Cortex-A8 1 GHz, LCD 800×480 capacitif, Wi-Fi, Bluetooth, micro, 8 Go. | Fiche commerciale historique. |
| [Test 70 Internet Tablet, Les Numériques (2010)](https://www.lesnumeriques.com/tablette-tactile/archos-70-internet-tablet-p10084/test.html) | Recoupe CPU, écran, stockage et radio. | Test historique, non réalisé sur les exemplaires du projet. |
| [Archos 70, fiche encyclopédique](https://en.wikipedia.org/wiki/Archos_70) | OMAP3630 et 256 Mo rapportés pour le modèle Internet Tablet. | Source secondaire ; RAM en conflit avec le wiki Qt, mesurer. |
| [Qt Wiki Archos Gen8](https://wiki.qt.io/ArchosGen8) | SDE, Linux BSP, Qt embedded/linuxfb, OpenEmbedded, périphériques Gen8. Indique 512 Mo partagés pour 70/101IT. | Archive de technologie ancienne, RAM contradictoire et liens potentiellement obsolètes. Dual-boot historique ne garantit ni disponibilité ni réversibilité sur chaque appareil. |
| [KDAB/OpenEmbedded-Archos](https://github.com/KDAB/OpenEmbedded-Archos) | Piste de BSP historique référencée par Qt Wiki. | Accès, version, licence, build et support exact à examiner. |
| [CNX Software, sources GPL et SDE Gen8 (2010)](https://www.cnx-software.com/2010/12/14/gpl-source-code-sde-for-archos-gen8-devices/) | Trace historique de la publication SDE et sources. | Retrouver les fichiers d'origine et confirmer intégrité, ne pas flasher depuis un miroir non vérifié. |
| [Buildroot, manuel officiel](https://buildroot.buildroot.org/downloads/manual/manual.html) | Configuration toolchains, headers noyau, rootfs embarqué. | Buildroot actuel et libc récente ne garantissent pas le support d'un noyau historique. |

À établir : sources Rockchip et board configs correspondant exactement aux appareils, méthode recovery et original firmware par révision, modules audio/Wi-Fi et licence, capacité mémoire réelle, alimentation et périphériques. Les photos et observations privées de toytoy sont des éléments d'inventaire, pas des résultats de tests logiciels. Aucun téléchargement ni exécution de firmware dans ce lot.

## Samsung GT-P7510 — sources de faisabilité

- [Manuel Samsung GT-P7510 (copie)](https://images10.newegg.com/User-Manual/User_Manual_34-131-139.pdf) : écran 10,1 pouces WXGA, 1 Go RAM, stockage interne, caméras et connectivité.
- [Fiche technique GT-P7510](https://www.planetenumerique.com/forum-et/les-fiches-techniques/Galaxy-tab-10-GT-P7510.html) : Tegra 2, 1280×800, 1 Go. Référence exacte et capacité du stockage à vérifier.
- [pmaports deviceinfo samsung-p4wifi](https://gitlab.com/postmarketOS/pmaports/-/blob/master/device/testing/device-samsung-p4wifi/deviceinfo) : définition **testing**, ARMv7, DTB tegra20, méthode Heimdall, résolution configurée 1280×720 (incohérente avec fiche écran → mesurer). Indice solide de portage mais pas preuve de support complet des périphériques.
- [LineageOS android_device_samsung_p4wifi](https://github.com/LineageOS/android_device_samsung_p4wifi) : définition de périphérique historique (Google I/O edition) ; ne pas supposer qu'un build est adapté à toute variante P7510.
- [Paquet p4wifi historique](https://pkgs.nura.eco/package/v24.12/postmarketos/armv7/device-samsung-p4wifi) : piste linux-postmarketos-grate. Confirmer maintenance, versions et état des drivers.
