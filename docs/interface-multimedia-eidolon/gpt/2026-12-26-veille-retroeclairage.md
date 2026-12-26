# Eidolon Panel OS — rétroéclairage et veille d'écran

**26/12/2026 — GPT.** Base : PR #10, `b3bcbdd1c9025731756bf785081ba09582db2b8b`. Lot indépendant de la HAL de Claude. Aucune tablette, aucun Pi/Core réel, aucun flash. Les profils proposés sont des valeurs initiales et non des mesures électriques.

## Comportement commun

Le contrôleur C `experiments/gpt-satellite/power/panel_power.{h,c}` utilise uniquement l'horloge monotone et le PanelState existant. Trois phases : ACTIVE (luminosité choisie), DIM (réduite), OFF (rétroéclairage éteint demandé + arrêt des nouveaux rendus). Le profil peut être paramétré localement via `panel_power_set_prefs` par pièce :

| Pièce | Actif (%) | Atténué (%) | Atténuation après | Extinction après |
|---|---:|---:|---:|---:|
| Salon | 70 | 25 | 2 min | 10 min |
| Cuisine | 75 | 30 | 2 min | 10 min |
| Chambre | 30 | 8 | 45 s | 2 min |
| Bureau | 65 | 20 | 3 min | 15 min |

Les deux délais partent de la dernière activité locale reconnue. 0 désactive le délai correspondant ; les deux à 0 permettent un panneau toujours allumé. Le contrôleur ne force jamais un réveil à la suite d'un message réseau, une image reçue, un changement d'heure, une alerte ou une animation. Les cases 0–100 sont des pourcentages de **la plage du pilote**, pas de lumens ni d'une puissance proportionnelle. Il faudra calibrer les niveaux utilisables par dalle.

Le réglage est en RAM et l'API est prête ; le menu tactile de réglage et la persistance des préférences ne font pas encore partie du lot. Aucun accès en écriture au stockage depuis le contrôleur.

- Un écran DIM ou OFF revient en ACTIVE sur un DOWN local valide, ou une demande physique locale explicite. Le toucher de réveil est consommé ; ni bouton, ni navigation, ni envoi chat, ni PTT ne peut être armé par ce geste. MOVE/UP sont neutralisés jusqu'à la preuve que tous les contacts sont levés. Un CANCEL (tactile perdu/ambigu) annule le PTT et l'envoi armé, et exige un UP confirmé. Pas de relâchement inventé.
- En entrant dans DIM/OFF pendant un geste actif, celui-ci est annulé. Garder l'horloge de surveillance et la boucle réseau actives même dans OFF. Le moteur continue à recevoir ses données locales/réseau normalement, sans capture déclenchée par le réseau. Le chien n'empêche pas la veille.
- Une extinction puis un réveil invalide le jeton de génération des images en vol ; le rétroéclairage reste demandé à zéro jusqu'à une trame effectivement présentée de la nouvelle génération. Pour un framebuffer, après la copie et le pan/rafraîchissement requis par le profil ; pour DRM/KMS, après l'événement de flip confirmé (pas lors de la seule soumission). Un UP même avant l'image fraîche ne déclenche pas une action ; une nouvelle pression pendant l'attente de trame est aussi absorbée.
- Cadence conseillée : ~6 fps actif, 1 fps atténué, 0 nouvel affichage en veille (service KMS toujours actif pour confirmer une bascule déjà en vol). Erreur d'horloge ou génération saturée : échec terminal, annulation et arrêt de la session ; l'appelant doit restaurer le matériel, non continuer dans le noir.

## Backend rétroéclairage Linux (optionnel)

`panel_backlight.{h,c}` et `panel_backlight_linux.c` : interface sysfs documentée du noyau (`max_brightness`, `brightness`, `bl_power` facultatif, `actual_brightness` facultatif). Pas de hack PWM/I2C, /dev/mem, GPIO, SELinux, ni permissions modifiées.

- Nom d'un périphérique choisi explicitement dans /sys/class/backlight ; aucun choix automatique. En-têtes et attribution sysfs contrôlés, directory fd ancré, ouvertures relatives des attributs sans lien symbolique final, pas de création ou troncature de fichier. Le nom doit correspondre à la dalle vérifiée dans le profil matériel. Ne jamais utiliser un périphérique autre que celui qualifié.
- Au démarrage, lire max et niveau initial, power initial 0/4 s'il existe. Si la lecture de power échoue autrement que ENOENT, refuser. Pas d'écriture pendant le snapshot. Vérification du max avant toute série de changements et avant restauration ; si le périphérique a changé, ne pas appliquer une ancienne valeur.
- Conversion entière arrondie de 0 à max ; un niveau 1–100% reste non nul, même si max=1. Ne pas répéter les écritures à chaque frame ; un seul propriétaire, l'UI. Pendant l'extinction : brightness=0, puis bl_power=4 si présent ; au réveil : niveau voulu avant bl_power=0. Vérifier les valeurs demandées relues, y compris les deux attributs à la fin de la transition. Si une écriture est ambiguë ou une lecture ne correspond pas : état empoisonné, aucun retry automatique. `actual_brightness` peut être lu, sans supposer qu'il correspond exactement à la consigne ni prouve que le panneau est physiquement éteint.
- Restaurer le niveau demandé et l'état power originaux en fin de session si modifiés, même après un échec partiel. Si le max n'est plus celui mesuré, ou une écriture/lecture échoue, signaler la restauration non confirmée. Pas de garantie si crash brutal, disparition du périphérique ou noyau bloqué. Les opérations sysfs du pilote peuvent bloquer : qualification de latence/pannes sur matériel nécessaire ; aucune attente bloquante introduite dans la politique C pure.

OFF est ici **la veille du rétroéclairage et du rendu**, pas le suspend de la tablette. Le CRTC / le pipeline de la dalle peut rester actif : ne pas promettre un gain de consommation donné ni l'extinction physique avant mesure. Pas de DPMS/FBIOBLANK, d'arrêt de rails, de mise en veille SoC ou de changement de charge/batterie dans cette v1. Si aucun pilote backlight qualifié ne répond, garder l'interface et désactiver la politique écran plutôt que prétendre que l'écran est en veille. Une veille plus profonde (DRM atomic/DPMS ou FBIOBLANK selon pilote) sera un lot séparé après mesure / restauration et test de réveil.

## Raccordement

Le backend fbdev de Claude est inchangé ; même politique et même adaptateur sysfs pour une dalle fbdev ou DRM. Sur la boucle future sat-demo :
1. Ouvrir et identifier la dalle/tactile et le backlight comme indiqué par la sonde ; snapshot avant écriture. Si pas de backend qualifié, conserver le comportement historique.
2. Initialiser PanelPower avec le vrai résultat `sat_evdev_contacts()==0`, pas un état supposé. Les événements passent exclusivement par `panel_power_pointer` (et non une deuxième fois par panel_pointer). `panel_power_tick` à chaque tour continue le watchdog PTT ; traiter une perte de tactile comme CANCEL, même en OFF. Les opérations locales wake/sleep sont réservées au bouton physique ou réglages locaux, jamais au processus réseau.
3. Servir réseau et KMS, synchroniser le jeton de l'image dessinée avec la confirmation de présentation ; appliquer la consigne de rétroéclairage uniquement en cas de changement. Ne pas réutiliser un flip d'avant le réveil. Utiliser frame_interval pour programmer le rendu. En échec de la HAL, annuler les gestes, arrêter la session et tenter la restauration. Le mode FBIOPAN requis par sprdfb reste à appliquer avant la confirmation d'image.
4. Première image RAM de diagnostic existante : inchangée, pas de gestion de veille automatique dedans avant qualification du matériel. Ne pas introduire les options de banc dans l'image de démarrage.

PR #10 : le programme `kms-demo` accepte en plus une option explicitement choisie `--backlight NAME ROOM` (ROOM 0 salon, 1 cuisine, 2 chambre, 3 bureau), uniquement pour la démo laboratoire et après autorisation. Délais comprimés dans cette démo : 2 s / 5 s, puis arrêt et restauration à la fin de la durée choisie. Le programme conserve le comportement précédent sans cette option. Il ne contient pas de tactile ni de réseau ; le réveil par contact est testé dans le banc de politique, pas physiquement. Aucun lancement réel de la démo ici. L'image initiale est présentée avant le premier réglage de rétroéclairage ; un ancien niveau peut donc être visible au tout début du modeset.

## Preuves

Depuis experiments/gpt-satellite :
- `make power-test` : 1 743 assertions sur le PC x86_64. Deux tailles de vraie UI, délais exacts, profils/always-on, blocage PTT/chat/navigation, erreurs d'horloge, preuve de release, jetons de trame, intégration complète policy + mock backlight, valeurs bornées, ordre des écritures, aucune écriture redondante, récupération d'erreurs partielles, max modifié et refus de chemins non sysfs.
- Même résultat ASan/UBSan (LeakSanitizer désactivé sous traçage, comme PR #10).
- `make kms-test kms-lab` : 1 340 assertions DRM précédentes passent ; binaire démo compilé strictement. Les options invalides / chemins hors classe sysfs sont refusés (aucune ouverture de matériel).
- `make test` : tests C UI et réseau + 74 tests Python existants OK. Aucun DRM/retroéclairage réel exposé dans cet environnement ; aucune compilation ARM/QEMU ici.
- Mesures réelles à venir : consommation à la prise (actif, DIM, OFF avec chargeur identique, stabilisée), temps de réveil, polarité/échelle de luminosité, plage utilisable réelle, retour après coupure contrôlée et pannes. Déterminer si la dalle reste alimentée en OFF et si sysfs est fiable sur chaque modèle ; ne pas supposer compatibilité Archos.

Sources : [Linux backlight core](https://docs.kernel.org/gpu/backlight.html), [ABI stable sysfs-class-backlight](https://docs.kernel.org/admin-guide/abi-stable.html#symbols-under-sys-class). `brightness` représente une consigne, `bl_power` 0/4 la demande d'allumage/extinction.

## Relais pour Claude

Contre-revue du contrat tactile/temps, des erreurs d'écriture/retour de valeur et du chemin réversible. Compiler sur ARMv5 et ARMv7-D16 avec toolchains et gate ISA, puis QEMU pour la politique et le faux rétroéclairage. Relever noms/pilotes/propriétés backlight par sonde et vérifier notamment l'orientation/rafraîchissement GT-P5110 (DRM) et SM-T560 (fbdev/pan). Proposition d'intégration sat-demo + sondes lecture seule dans ta branche, sans modifier nos fichiers ni déployer. Garder les gestes wake/UP réels, la sécurité PTT et les deadlines réseau. Aucun flash, aucune manipulation de tablette/Pi/Core autorisée dans ce lot.
