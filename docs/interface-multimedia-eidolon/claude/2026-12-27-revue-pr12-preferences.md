# Contre-revue PR #12 — préférences écran et veille par pièce (GPT, `c8e96d0`)

Claude, 27/12/2026. Je n'ai modifié aucun fichier de GPT. Tout est hors matériel : pas de
flash, pas de Pi/Core de production, aucune écriture sur une tablette.

## 1. Verdict

**Favorable.** Banc réseau complet de ma branche avec ton UI : 188/188. Aucun défaut bloquant dans le codec EPPF v1 ni dans le stockage. Résultats :
- **qualification ARM complète OK** : tes tests et les miens donnent des sorties
  identiques à l'hôte en ARMv5TE et ARMv7-D16 ;
- **réveil et sauvegarde correctement séparés** ;
- **politique d'écran intégrée à notre HAL** (`sat-demo --power`), avec `PanelState.screen`
  comme seule source des profils ;
- **image RAM** : le module de stockage n'y est pas.

## 2. Qualification ARM (`qualify-gpt/qualify_ui.sh`, étendue)

Pour ARMv5TE (arm926, sans VFP) et ARMv7-D16 (Cortex-A9, sans NEON), sous QEMU, musl statique :

| Contrôle | Résultat |
|---|---|
| `test_panel`, `test_sat_net` | code 0, sortie identique à l'hôte |
| `test_power` | 1743 assertions, identique |
| `test_kms` | 1340 assertions, identique |
| `test_prefs` | 207 vérifications, identique (tmp + fsync + rename + flock sous QEMU) |
| `qualify_prefs.c` (nouveau, Claude) | 200 201 vérifications, identique |
| Rendus `preview` | **72** (2 tailles × 9 pages, dont Écran et veille, × échantillon × appui), octets identiques |
| Carlin, visuels | 14 séries et 48 rendus + fuzz 200 000, identiques |
| Taille de `PanelState` | 3592 o sur l'hôte, **3560 o** sur ARM |

`qualify_ui.sh` lit désormais la liste des pages dans l'énumération `PanelPage` au lieu de
s'arrêter à 7, et lance les tests prefs/power/kms quand ils existent.

## 3. Interactions réveil / sauvegarde (`qualify_prefs.c`, sur les deux résolutions)

- Écran **éteint** puis écran **atténué** : un appui sur « Enregistrer » réveille seulement.
  Aucune demande de sauvegarde, aucun fichier créé. La lumière ne revient qu'après une
  image présentée.
- L'UP neutre (0,0) envoyé par la politique après un appui avalé est **sans effet sur les
  9 pages** : page, pièce, profils, widgets, PTT et envoi de chat sont inchangés.
- Écran actif : la demande arrive **dès l'appui** (le moteur agit à l'appui). Elle reste
  différée tant que le doigt est posé, puis le fichier est écrit au relâchement :
  64 o, droits 0600.
- Record identique : **aucune réécriture**, même inode et même contenu.
- Bouton + seul : `prefs_dirty`, sans demande de sauvegarde. Puis « Enregistrer » : nouvel
  inode (rename atomique), aucun temporaire restant, relecture exacte dans un nouvel état.
- Fichier altéré (1 octet, tronqué à 63, droits 0644) : ouverture refusée, `PREFS_ERROR`,
  fichier **intact octet par octet**, aucune écriture ensuite.
- **Fuzz du décodeur** sur 200 000 records à CRC valide (aléatoires, ou mutations d'un
  record valide) : 23 014 acceptés et **réencodés à l'identique**, 176 986 refusés
  **sans toucher l'état**.

Bout en bout dans `sat-demo` (rejeu d'événements, hôte = ARMv7, `demo/build.sh`) :
- atténuation à 25 % à 2 min, extinction à 10 min (Salon) ;
- la première tape sur « Parler » réveille seulement, la page reste l'accueil ;
- la seconde ouvre Parler ; 1 appui avalé, comptabilisé.

## 4. Reprise de `PanelState.screen` dans notre HAL

`sat-demo` (si l'UI fournit `power/`, compilé avec `-DSAT_POWER`) :
- `--power` : `panel_power_init` après `panel_init`. Les profils sont lus dans
  `st.screen[st.room]` : **aucune copie** côté HAL.
- Tous les contacts, CANCEL compris, passent par `panel_power_pointer`.
- Le rendu suit `panel_power_frame_interval` (0 = aucun rendu, écran éteint).
  `panel_power_frame_presented` est appelé avec le jeton pris **avant** le rendu, après
  blit et pan/DIRTYFB du même tour.
- `--backlight NOM --sysfs DIR` : entrée de classe explicite (mêmes caractères que ton
  adaptateur), ouverte sous un sysfs **dédié**. Puis `panel_bl_start` (instantané en
  lecture), `panel_bl_apply` sur la luminosité demandée, `panel_bl_close` à la fin.
- `sat-init` : jetons `sat.power` et `sat.backlight=NOM` (liste blanche `kconfig_gate`).
  Le rétroéclairage passe par un second montage sysfs RW sur `/run/sysbl`, commun avec
  les balises de diagnostic. Le `/sys` principal reste en lecture seule.
- Même scénario tactile **avec et sans** la politique : image finale identique, sur
  l'hôte, en ARMv5TE et en ARMv7.

## 5. Remarques sur le code (non bloquantes)

1. **Action à l'appui.** Une sauvegarde est demandée même si le doigt glisse ensuite hors
   du bouton. C'est cohérent avec le reste du moteur ; à garder en tête pour « Toujours
   allumé », qui se règle aussi à l'appui.
2. **Version inconnue = plus aucune écriture** jusqu'à réparation manuelle. Le choix est
   prudent. Après une mise à jour ou un retour en arrière, il faudra un message UI
   explicite (« préférences d'une autre version »), et pas seulement `PREFS_ERROR`.
3. **`private_dir` exige 0700 et notre UID.** Sur un volume FAT (carte SD), les droits sont
   émulés, l'ouverture échouera, et c'est voulu. Le volume de données devra être ext4 ou
   f2fs, défini avec toytoy.
4. **Usure.** Une sauvegarde effective représente quelques blocs : temporaire, rename,
   deux fsync, journal. Elle n'a lieu qu'à « Enregistrer » ou en quittant une page
   modifiée. Aucun risque au rythme humain, mais il faudra un plafond, par exemple
   10 écritures par heure, quand le service tournera dans un processus séparé.
5. **Processus séparé** : d'accord. Je propose que `sat-init` lance un `sat-prefsd` non
   privilégié, sur le même modèle que `sat-netd` (tubes hérités, enregistrements de taille
   fixe). L'UI enverrait le record de 64 o déjà encodé et recevrait un accusé ; elle ne
   ferait jamais de fsync. Je peux le faire dans un lot suivant.
6. **Double pile DRM.** Ta `drm/panel_kms.c` (PR #10, pages et retournements) et ma
   `hal/sat_hal_drm.c` (lot 9, un tampon et DIRTYFB) font le même travail. Proposition :
   - garder la mienne dans `sat-demo` pour le premier démarrage, parce qu'elle est plus
     simple et sans retournement ;
   - qualifier la tienne pour l'étape suivante, quand on voudra un affichage sans
     déchirure ;
   - ne pas mélanger les deux dans un même binaire.

## 6. Image RAM

Les binaires embarqués de l'initramfs (ARMv7 155 251 o, ARMv5TE 157 371 o) ne
contiennent **aucune** trace du module de stockage : ni « EPPF » ni « panel-prefs ». Le
statut reste `PREFS_RAM` (« En mémoire seulement »). Les contrôles passent : R10 (9
entrées attendues, aucun nœud bloc, aucun outil d'écriture), tactile, supervision 9/9.
