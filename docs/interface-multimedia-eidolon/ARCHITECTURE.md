# Architecture proposée — client mince natif

**Direction retenue par toytoy : OS maison minimaliste ultra léger et rapide.** Il s'agit de composer un OS embarqué à partir de composants libres (noyau Linux, init, pilotes et runtime minimal), pas d'écrire un noyau à partir de zéro ni de mettre Android en thème kiosque comme résultat final.

## Découpage

```text
         Tablette Eidolon Satellite OS
  UI locale (800×480 et adaptative), état et cache
  Audio / vidéo / entrées / écran / gestion énergie
  Client API + authentification + heartbeat
  HAL (display/input/audio/network/camera/power)
  Init minimal + rootfs petit / données séparées
  Kernel Linux + BSP et pilotes propres au modèle
                      │ LAN isolé, identité par terminal
                      ▼
            Relais local (Raspberry Pi)
         API étroite / authentification / état
              ├── Eidolon Maison / Darme
              └── Core → STT / LLM / TTS / Memory
```

Ne pas installer de service sur des machines réelles à ce stade. Définir les contrats à partir de simulateurs ; Core et Maison restent maîtres de leurs API et politiques.

### Pistes de portage, à comparer

| Option | Intérêt | Risque | Position |
|---|---|---|---|
| A : kernel/BSP existant + rootfs Linux maison BusyBox + client natif | Réutilise les pilotes de la tablette, poids et contrôle optimaux, chemin le plus plausible Gen8 | Noyau obsolète, ABI/libc, modules binaires, dépendances propriétaires, W-Fi/audio/suspend à reprendre | **Priorité**, puis durcir/moderniser si possible. |
| B : Linux maintenu + BSP/driver portés | Meilleure maintenance, sécurité, pérennité | Très difficile pour RK2808/RK2818 et périphériques hérités ; documentation et firmware limités | R&D après preuve minimale ; n'engager que si viable. |
| C : Android stock ou image connue + petit client natif adapté | Diagnostic rapide du matériel et validation du protocole sans reflasher | Android ancien non maintenu, API/TLS obsolètes, overhead | Uniquement banc de référence/solution de repli temporaire, **pas le produit final**. |
| D : client framebuffer distant (images partielles, commandes tactiles) | UI très légère côté appareil, réutilisable sur petits profils, logique déportée | Latence, trafic, fonctionnement hors réseau médiocre, redimensionnement | Comparer en prototype ; éviter flux vidéo complet en continu pour un tableau de bord. |
| E : reconstruction de tablette autour d'un contrôleur SBC et LCD/tactile | Sauvetage matériel quand vrai SoC inutilisable | Brochage, contrôleur LCD, coût, consommation, intégration mécanique | Dernier recours après qualification de la dalle, pas une hypothèse de compatibilité. |

### Construction et runtime

- Une base commune de code et protocoles, plusieurs builds selon ISA (ARMv5TE vs ARMv7-A ; vérifier endian/ABI et FPU), kernel/bootloader/partitions par modèle. Pas une image universelle. Le Tegra 2 de la GT-P7510 impose aussi de ne pas supposer NEON sur ARMv7 ; construire/tester une variante compatible. L'interface et les tests devront s'adapter à 800×480 et 1280×800 (résolutions mesurées).
- Buildroot/OpenEmbedded historique, toolchain croisée archivée ; BusyBox init ou init équivalent, pas d'environnement de bureau complet. Choisir libc/versions de toolchain après identification du noyau : un Buildroot moderne ne fonctionne pas automatiquement sur Linux 2.6.x. Kernel headers et exigences de syscall compatibles ; mesurer sur vrai appareil.
- Build reproductible (sources, versions, patches, SHA-256, config, manifeste licences, procédure locale). Aucun binaire propriétaire inconnu ou image tierce non vérifiée redistribué. Étudier obligations GPL et droits de firmware. Éviter SDK/runtime abandonné sans isolement.
- UI native légère en C/C++ (ou autre langage compilé après mesure) via framebuffer/evdev + petit toolkit (LVGL avec backend compatible à tester, rendu logiciel custom, SDL historique comme comparatif). Qt embarqué historique documenté pour Gen8 mais potentiellement trop lourd ; pas de Chromium/Electron. 800×480 RGB565 ≈0,73 Mio par tampon ; double tampon ≈1,46 Mio hors images, préférer zones modifiées, limiter allocations et fréquence de rafraîchissement.
- Rootfs lecture seule si faisable, configuration et logs bornés en partition dédiée ; watchdog, démarrage auto client, fallback écran d'état. Sauvegarde/restauration adaptée aux partitions exactes, rollback sans supposer A/B sur NAND ancienne. Aucun flash avant sauvegarde vérifiée et voie de récupération validée.
- Audio ALSA (si exposé), PCM mono 16 kHz 16 bits pour STT (32 kB/s, ~256 kb/s brut), flux de réponse WAV/PCM pour prototype et codec compressé simple après mesure. Push-to-talk par défaut. Pas de traitement IA, pas d'écoute continue ; éventuel wake-word uniquement lot distinct avec autorisation et mesure.
- Images redimensionnées sur serveur, streaming audio mesuré ; vidéo optionnelle, premier essai basse résolution, comparer décodage matériel si accessible/licite vs logiciel. Caméra opt-in uniquement, aucun flux permanent.

### UI proposée

Écran principal lisible : heure, état de connexion visible, 2–4 cartes utiles (Maison, conversation, médias, alertes), navigation tactile adaptée au résistif, gros boutons accessibles. Écran conversation avec appui pour parler, indicateur explicite de micro/caméra, annulation et écoute de réponse, mode texte. Modes Display/Voice/Vision réservés aux capacités disponibles. Affichage dégradé local « hors connexion », horodatage de la dernière donnée, aucune valeur périmée présentée comme live. Mode nuit, facteur de luminosité, écran éteint si inactif. Aucun accès admin direct.

### Interface réseau (contrat v0 à simuler, pas une API existante)

Évaluer HTTP(S) requête/réponse + événements WebSocket/MQTT, ou transport binaire simple sur un relais local. Événements versionnés (device.hello, device.health, dashboard.snapshot, user.intent, audio.session, notification), identifiant de message/session, horodatage, capacités, statut d'erreur, timeouts, taille maximale, backoff et déduplication. Les commandes sensibles demandent une validation côté Core/Darme ; aucun accès shell, clé admin, port d'inférence ni stockage mémoire direct. Mode Display lecture seule d'abord.

Terminal non fiable par défaut : identité/secret par appareil, révocation, droits minimaux, authentifier le serveur et refuser les connexions invalides. Vérifier primitives TLS modernes réalisables sur la cible ; **ne pas désactiver la validation des certificats**. Si stack trop ancienne pour un transport sécurisé, rester sur banc isolé à données synthétiques sans accès production ; ne pas confondre LAN avec confiance. Segmenter réseau et restreindre le trafic ; aucun accès Internet, mise à jour signée vérifiable avant déploiement. Aucune captation caméra/micro automatique, pas de conservation audio brute par défaut. Protection et autorisations des actions restent côté serveur.

## Portabilité

Chaque profil contient une fiche détection et capacités, configuration de build, adaptateur matériel, manifeste des dépendances et tests. La UI doit fonctionner aussi avec clavier/souris sur simulation et se dégrader sans caméra, micro, GPU ou Wi-Fi. Ne pas créer un fork UI par modèle. L'architecture sera réévaluée après tests ARMv5 et ARMv7.
